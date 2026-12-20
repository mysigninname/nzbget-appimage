# NZBGet AppImage

The Linux release workflow creates Sharun-based AppImages for x86_64 and
aarch64. Launching the AppImage opens the NZBGet web interface in a desktop
window. The tray menu shows download status and speed, opens the window, and
pauses or resumes downloading, post-processing, and NZB scanning together.
**Quit** closes the desktop and stops NZBGet, including an already-running
server connected to the desktop. **Options > Quit NZBGet** does the same.

Under **Options**, enable **Keep running in tray when the window closes** to
keep the server and tray icon active after closing the window. By default,
closing the window stops the connected server, including one that was already
running. A desktop environment that supports
StatusNotifier/AppIndicator icons is required for the tray; if no tray is
available, closing the window cannot hide the application.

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
