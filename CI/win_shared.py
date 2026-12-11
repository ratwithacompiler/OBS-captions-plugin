import os
import re
import shutil
import sys
import subprocess

from pathlib import Path


def spa(line: str):
	args = line.split(" ")
	return [i for i in args if i]


def download(url: str, target_path: Path):
	check_call([*spa("curl -L -f --retry 10 -o"), str(target_path), url])


def unzip(zipfile: Path, target_path: Path):
	check_call(["7z", "x", "-y", str(zipfile), f"-o{str(target_path)}"])


def check_call(args: list, cwd = None, shell = False):
	cwd = str(cwd) if cwd else None
	print(f"calling {args !r} in cwd: {cwd !r}, shell={shell}")
	sys.stdout.flush()
	return subprocess.check_call(args, cwd = cwd, shell = shell)


def eprint(*args, **kwargs):
	print(*args, **kwargs, file = sys.stderr)


def get_version_string(cmakelists: Path):
	cmake_text = cmakelists.read_text()
	cmake_text = re.sub(r"\s+", "", cmake_text)
	version = re.search('set\(VERSION_STRING"(.*?)"\)', cmake_text).group(1)
	if not version:
		raise ValueError("no version found")
	print(f"VERSION_STRING: {version!r}")
	return version


PLUGIN_NAME = "captions-plugin-rat"


def package_zip(release: Path, installed_dir: Path, version: str):
	release_name = f"{PLUGIN_NAME}-{version}-windows"
	staging = release.joinpath(release_name)
	zip_path = release.joinpath(f"{release_name}.zip")
	if staging.exists():
		shutil.rmtree(staging)
	if zip_path.exists():
		zip_path.unlink()

	plugin_dir = staging.joinpath(PLUGIN_NAME)
	plugin_dir.mkdir(parents = True)

	plugin_dll = installed_dir.joinpath("lib", f"{PLUGIN_NAME}.dll")
	print(f"copying  {plugin_dll!r} -> {plugin_dir!r}")
	shutil.copy(plugin_dll, plugin_dir)
	shutil.copy(Path(__file__).parent.joinpath("release_files", "windows", "Readme.md"), staging)

	check_call(["7z", "a", "-r", str(zip_path), PLUGIN_NAME, "Readme.md"], cwd = staging)
	check_call(["7z", "l", str(zip_path)])


def get_google_api_key_arg():
	google_api_key = os.environ.get("GOOGLE_API_KEY")
	if google_api_key:
		print("building with hardcoded API key", len(google_api_key))
		google_api_key_arg = f"-DGOOGLE_API_KEY={google_api_key}"
	else:
		print("building with UI for user provided API key")
		google_api_key_arg = "-DENABLE_CUSTOM_API_KEY=ON"

	return google_api_key_arg


# plibsys (HTTP variant's socket lib): pinned checkout (same pin as
# CI/http/clone_plibsys.sh) plus, Windows only, the repo's socket-wakeup patch
# (CI/http/plibsys-socket-wakeup.patch); the .cmd marks a finished, patched
# checkout with plibsys/.patched-<pin>, anything else is re-cloned.
PLIBSYS_PIN = "15da22f4bc0b311df071ea766387e902d088ee0e"


def ensure_plibsys(root_dir: Path, ci_root_dir: Path):
	if ci_root_dir.joinpath("plibsys", f".patched-{PLIBSYS_PIN}").exists():
		print(f"plibsys: patched checkout {PLIBSYS_PIN} present, leaving")
		return
	print("plibsys: no patched checkout, cloning")
	check_call(["cmd", "/C", str(root_dir.joinpath("clone_plibsys.cmd")), PLIBSYS_PIN], cwd = ci_root_dir)
