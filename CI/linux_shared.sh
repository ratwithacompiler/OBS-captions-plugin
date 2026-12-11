#!/bin/bash

# expects CWD = CI_build, $ROOT_DIR = the variant dir (CI/http or CI/grpc), $VERSION_STRING set
function linux_make_release_zip() {
  set -e

  local PLUGIN_NAME="captions-plugin-rat"
  local RELEASE_NAME="$PLUGIN_NAME-$VERSION_STRING-linux"
  local RELEASE_FOLDER="release/$RELEASE_NAME"

  rm -rf "$RELEASE_FOLDER" "$RELEASE_FOLDER.zip"
  mkdir -p "$RELEASE_FOLDER/$PLUGIN_NAME"
  cp -v "installed/lib/$PLUGIN_NAME.so" "$RELEASE_FOLDER/$PLUGIN_NAME/"
  cp -v "$ROOT_DIR"/../release_files/linux/Readme.md "$RELEASE_FOLDER"

  (cd "$RELEASE_FOLDER" && zip -r "../$RELEASE_NAME.zip" .)
  unzip -l "$RELEASE_FOLDER.zip"
  du -chd1 && df -lh
  ls -lR "$RELEASE_FOLDER"
}
