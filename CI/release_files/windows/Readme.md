Captions plugin by Rat, Windows build. Requires OBS 33 or newer.

Install:

* Close OBS if running
* Copy the `captions-plugin-rat` folder into `C:\ProgramData\obs-studio\plugins\`
    * `C:\ProgramData` is a hidden folder: paste the path into the Explorer address bar
    * Create the `plugins` folder if it does not exist yet
    * The final path must be `C:\ProgramData\obs-studio\plugins\captions-plugin-rat\captions-plugin-rat.dll`
    * Portable OBS: use the `plugins` folder inside the OBS folder instead
* Remove older versions of the plugin, otherwise OBS loads both:
    * Delete `obs_google_caption_plugin.dll` from the `obs-plugins\64bit` folder inside the OBS folder
      (usually `C:\Program Files\obs-studio\obs-plugins\64bit\`)
* Start OBS. There should now be a `Captions plugin by Rat` option in the `Tools` menu
    * In older versions it was called `Cloud Closed Captions`
