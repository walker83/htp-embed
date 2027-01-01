# Reaching Hexagon HTP from Termux without root

This is the part Qualcomm doesn't document, so here is the full picture as observed on a
Galaxy Z Flip 6 (Snapdragon 8 Gen 3, stock Android 16).

## The three walls

1. **Device node**: `/dev/adsprpc-smd` (SELinux label `vendor_qdsp_device`) allows
   `read`+`ioctl` for `untrusted_app` domains but **not `open`** — Termux can't even open it
   read-only, so the classic "just talk to the char device" route is dead without root.
2. **Signed PD**: the default fastRPC user daemon (PD) for NPU workloads must be a
   *signed* process — an arbitrary Termux binary fails with `0x72` / `open_shell
   Permission denied` when the QNN HTP backend tries to spawn its session.
3. **Linker namespace**: `/vendor/lib64` is not in Termux's `permitted_paths`, so even with
   the files on disk, `dlopen` of vendor libraries fails from a plain `LD_LIBRARY_PATH`.

## The working combination

| step | what | why it works |
|---|---|---|
| 1 | `dlopen("libcdsprpc.so")` from a **copied** location (e.g. `$HOME/htp-embed/lib`), `LD_LIBRARY_PATH` points there | `/data` **is** in Termux's permitted paths — a copy of the vendor lib loads fine; the original path never has to |
| 2 | `remote_session_control(2, {domain: 3 /*CDSP*/, enable: 1})` | opens an **unsigned PD** session for our PID before QNN loads its skel — the unsigned-PD gate exists precisely for dynamically-loaded third-party compute, and it does **not** require the signed-PD permission |
| 3 | QNN HTP stub + V75 skel + `libvmmem` + `vendor.qti.hardware.dsp@1.0` from the Google AI Edge Gallery APK, staged in `$DIR/lib`, exposed via `ADSP_LIBRARY_PATH` | the skel is what gets pushed to the DSP; `ADSP_LIBRARY_PATH` is the search path the on-device loader uses, and it consults our writable dir |
| 4 | `liblitert-lm.so` + `libLiteRtDispatch_Qualcomm.so` (same APK) | LiteRT-LM's dispatch layer drives QNN; both are bionic builds so they link cleanly under Termux |

Log line you *want* to see on the first run (from QNN's own logging):

```
INFO: [litert_dispatch_device_context.cc:308] Reusing cached QNN context for bytecode ...
```

And one line to **ignore** (a known false alarm):

```
NPU accelerator could not be loaded ... NotFound
```

That is the initial probe for a different accelerator flavor; the HTP backend loads right
after it. Do not treat it as failure.

## Failure signatures

| symptom | meaning |
|---|---|
| `0x72` / `open_shell Permission denied` | unsigned PD step skipped — `LIB_CDSPRPC` env not set, or `remote_session_control` returned non-zero |
| dlopen fails for vendor libs | files are under a path outside Termux's namespace, or non-bionic builds (e.g. host Linux `.so`s) |
| engine loads but every embed returns garbage | you are on the CPU fallback; check `/health`'s `backend` field and the load-time log |

## How to verify NPU is actually used

`adb logcat` during a request should show QNN/HTP activity lines from the skel; at rest the
`cdsp` frequency node moves during inference:

```
cat /sys/class/devfreq/<cdsp>/cur_freq   # non-idle during embed calls
```

## Caveats

- This is an **undocumented channel**. A vendor OTA can tighten SELinux policy or change the
  PD negotiation; nothing here is guaranteed across Android upgrades. (It has survived
  several Samsung security patches as of early 2027.)
- One unsigned-PD session per model: LiteRT loads a single QNN context binary at a time.
- The session dies with the process — keep the server long-lived (that is the whole point).
