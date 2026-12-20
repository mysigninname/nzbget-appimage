# NZBGet AppImage

The Linux release workflow creates Sharun-based AppImages for x86_64 and
aarch64. The AppImage starts NZBGet as a daemon; open
http://localhost:6789 in a browser to use the web interface.

Make the downloaded AppImage executable, then run it.

On first launch, the AppImage creates
`$XDG_CONFIG_HOME/nzbget/nzbget.conf` (or `~/.config/nzbget/nzbget.conf`) from
the bundled template. Downloads are stored under `~/downloads` by default.
The web interface listens on localhost by default.

The AppImages are built from the same static Linux binaries and unpackers as
the existing Linux release packages. Sharun is used to launch the bundled
binary from the AppImage.
