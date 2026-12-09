# libpvr1-v4h-gnome — GPU-accelerated GNOME on PowerVR (R-Car V4H Sparrow Hawk)

`libpvr1-v4h-gnome`: a shim + a set of dpkg-diverted wrappers that get the Ubuntu
GNOME desktop and common GUI tools onto the PowerVR GPU. Depends on
`libpvr1-v4h`. `make` cross-compiles `src/` and builds the deb (needs
`gcc-aarch64-linux-gnu` + EGL headers).
