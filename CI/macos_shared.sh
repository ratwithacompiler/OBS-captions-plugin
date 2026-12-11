#!/bin/bash

# SDK probe + arch + cmake selection shared by the macos setup_deps/build stages.
# sets SDKROOT, OSX_ARCHITECTURES and CMAKE
function macos_stage_env() {
  ls -ltrgh /Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/ || true
  if [ -z "$SDKROOT" ]; then
    # CMake >= 4 no longer sets CMAKE_OSX_SYSROOT by default, but OBS's cmake
    # parses the SDK version out of that path, so pick a versioned SDK explicitly.
    SDK_CANDIDATE="$(ls -d "$(xcode-select -p)"/Platforms/MacOSX.platform/Developer/SDKs/MacOSX[0-9]*.[0-9]*.sdk 2>/dev/null | sort -V | tail -n 1)"
    if [ -n "$SDK_CANDIDATE" ]; then
      export SDKROOT="$SDK_CANDIDATE"
    fi
  fi
  echo "SDKROOT: $SDKROOT"

  OSX_ARCHITECTURES="x86_64;arm64"
  if [ -n "$TARGET_ARCH" ]; then
    echo "using env arch: $TARGET_ARCH"
    OSX_ARCHITECTURES="$TARGET_ARCH"
  fi
  echo "OSX_ARCHITECTURES: $OSX_ARCHITECTURES"

  CMAKE=cmake
  if [ -e /usr/local/bin/cmake ]; then
    CMAKE=/usr/local/bin/cmake
  fi
  echo "CMAKE: $CMAKE"
}

# expects CWD = CI_build, $ROOT_DIR = the variant dir (CI/http or CI/grpc), $VERSION_STRING set
function macos_make_release_zip() {
  set -e

  local PLUGIN_NAME="captions-plugin-rat"
  local libfile="$PLUGIN_NAME.so"
  cp -v "installed/lib/$libfile" "$libfile"

  #make rpaths relative, OBS 28+
  otool -L "$libfile"
  otool -l "$libfile" | egrep /

  echo change rpaths
  install_name_tool -change obs-frontend-api.dylib @executable_path/../Frameworks/obs-frontend-api.dylib \
    -change libobs.framework/Versions/A/libobs @executable_path/../Frameworks/libobs.framework/Versions/A/libobs \
    "$libfile"

  otool -L "$libfile"
  otool -l "$libfile"

  plugin_dir="$PLUGIN_NAME.plugin"
  if [ -d "$plugin_dir" ]; then
    echo "deleting $plugin_dir"
    rm -rf "$plugin_dir"
  fi

  mkdir -p "$plugin_dir"
  cd "$plugin_dir"
  mkdir -p Contents/MacOS Contents/Resources
  cp -v "../$libfile" "Contents/MacOS/$PLUGIN_NAME"

  cat >Contents/Info.plist <<EOFMARK
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple Computer//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleName</key>
	<string>$PLUGIN_NAME</string>
	<key>CFBundleIdentifier</key>
	<string>com.ratcaptions.$PLUGIN_NAME</string>
	<key>CFBundleVersion</key>
	<string></string>
	<key>CFBundleShortVersionString</key>
	<string></string>
	<key>CFBundleInfoDictionaryVersion</key>
	<string>6.0</string>
	<key>CFBundleExecutable</key>
	<string>$PLUGIN_NAME</string>
	<key>CFBundlePackageType</key>
	<string>BNDL</string>
	<key>CFBundleSupportedPlatforms</key>
	<array>
		<string>MacOSX</string>
	</array>
	<key>LSMinimumSystemVersion</key>
	<string>10.13</string>
</dict>
</plist>
EOFMARK
  cd ..

  local RELEASE_NAME="$PLUGIN_NAME-$VERSION_STRING-macos"
  local RELEASE_FOLDER="release/$RELEASE_NAME"

  rm -rf "$RELEASE_FOLDER" "$RELEASE_FOLDER.zip"
  mkdir -p "$RELEASE_FOLDER"
  mv -v "$plugin_dir" "$RELEASE_FOLDER/"
  cp -v "$ROOT_DIR"/../release_files/macos/Readme.md "$RELEASE_FOLDER"

  (cd "$RELEASE_FOLDER" && zip -r "../$RELEASE_NAME.zip" .)
  unzip -l "$RELEASE_FOLDER.zip"
  (cd release && find .)

  du -chd1 && df -lh
  ls -l "$RELEASE_FOLDER"
}
