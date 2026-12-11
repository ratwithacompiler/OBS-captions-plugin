Captions plugin by Rat, macOS build. Requires OBS 33 or newer.

Install:

* Close OBS if running
* Copy `captions-plugin-rat.plugin` into `~/Library/Application Support/obs-studio/plugins/`
    * Create the `plugins` folder if it does not exist yet
* Remove older versions of the plugin, otherwise OBS loads both:
    * Delete `cloud-closed-captions.plugin` from that same folder if it exists
* Start OBS. There should now be a `Captions plugin by Rat` option in the `Tools` menu
    * In older versions it was called `Cloud Closed Captions`
* If macOS blocks the plugin because it can't verify it (the plugin is not signed):
    * Open `System Settings -> Privacy & Security`, click `Allow Anyway` next to the message about
      `captions-plugin-rat` and restart OBS
    * Or run in Terminal:
      `xattr -dr com.apple.quarantine ~/Library/Application\ Support/obs-studio/plugins/captions-plugin-rat.plugin`
