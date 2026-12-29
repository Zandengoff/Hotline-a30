# Build from source

The A30 build needs the shared **`a30-toolchain:latest`** Docker image (GCC
13.3 ARMv7 hard-float toolchain, A30 sysroot and SDL2 headers), a host with
Python 3.8+ and `numpy` + `Pillow`, and the upstream PSP project:

```sh
git clone https://github.com/jorgechavezxyz/hotline-psp upstream/hotline-psp
git -C upstream/hotline-psp checkout 12466cd
sh spike/a30/build_a30.sh
sh a30/tools/build_mksongs_host.sh
sh a30/build.sh
```

Full requirements, package layout and test commands:
[`a30/README.md`](../a30/README.md) · package and prep details:
[`a30/package/README.md`](../a30/package/README.md) · GLES2 backend notes:
[`spike/gl/README.md`](../spike/gl/README.md)

`a30/pins.env` contains the exact hashes of the reference build; rebuilds with
a different compiler/toolchain need the expected hashes updated (or the
`EXPECT_*` environment variables overridden).
