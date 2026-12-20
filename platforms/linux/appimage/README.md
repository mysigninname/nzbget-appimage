# NZBGet AppImage

The Linux release workflow creates Sharun-based AppImages for x86_64 and
aarch64. Launching the AppImage opens the NZBGet web interface in a desktop
window. Closing the window stops the server started by that window; an
already-running NZBGet server is left running.

Make the downloaded AppImage executable, then run it.

On first launch, the AppImage creates
`$XDG_CONFIG_HOME/nzbget/nzbget.conf` (or `~/.config/nzbget/nzbget.conf`) from
the bundled template. Downloads are stored under `~/downloads` by default.
The web interface listens on localhost by default.
Command-line options are passed directly to NZBGet; for example, use `-D` to
start it as a background daemon.

The AppImages are built from the same static Linux binaries and unpackers as
the existing Linux release packages. Sharun is used to launch the bundled
binary from the AppImage.
