Captions plugin by Rat, Linux build.

Linux support is not well tested yet. Built on an Ubuntu 24.04 image, so it may have issues on older systems.
Requires OBS 33 or newer.

Install:

* Close OBS if running
* Copy the `captions-plugin-rat` folder into `~/.local/share/obs-studio/plugins/`
    * Create the `plugins` folder if it does not exist yet
    * The final path must be `~/.local/share/obs-studio/plugins/captions-plugin-rat/captions-plugin-rat.so`
    * If `$XDG_DATA_HOME` is set, use `$XDG_DATA_HOME/obs-studio/plugins/` instead
    * Flatpak OBS (untested): `~/.var/app/com.obsproject.Studio/data/obs-studio/plugins/`
* Remove older versions of the plugin, otherwise OBS loads both:
    * Delete the folder `~/.config/obs-studio/plugins/libobs_google_caption_plugin/` if it exists
    * Delete `libobs_google_caption_plugin.so` from the system `obs-plugins` folder
      (e.g. `/usr/lib/x86_64-linux-gnu/obs-plugins/`) if you put it there
* Start OBS. There should now be a `Captions plugin by Rat` option in the `Tools` menu
    * In older versions it was called `Cloud Closed Captions`
