import os
import shutil
import sys

from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parent.parent))

from win_shared import check_call, PLUGIN_NAME

INSTALLER_SCRIPT = Path(__file__).resolve().parent.joinpath("installer.iss")


def find_iscc():
	# Inno Setup's command line compiler: on PATH, or in the default install folder
	found = shutil.which("ISCC")
	if found:
		return Path(found)
	for var in ("ProgramFiles(x86)", "ProgramFiles"):
		base = os.environ.get(var)
		if not base:
			continue
		candidate = Path(base).joinpath("Inno Setup 6", "ISCC.exe")
		if candidate.exists():
			return candidate
	return None


def compile_installer(iscc: Path, version: str, plugin_dll: Path, out_dir: Path, out_name: str):
	check_call([
		str(iscc),
		"/Q",
		f"/DAppVersion={version}",
		f"/DPluginName={PLUGIN_NAME}",
		f"/DSourceDll={plugin_dll}",
		f"/O{out_dir}",
		f"/F{out_name}",
		str(INSTALLER_SCRIPT),
	])
	return out_dir.joinpath(f"{out_name}.exe")


def build_installer(release: Path, installed_dir: Path, version: str):
	installer_name = f"{PLUGIN_NAME}-{version}-windows-installer"
	installer_path = release.joinpath(f"{installer_name}.exe")
	if installer_path.exists():
		installer_path.unlink()

	iscc = find_iscc()
	if not iscc:
		# optional for local builds, but a CI build must never silently lose the installer
		if os.environ.get("CI"):
			raise RuntimeError("Inno Setup (ISCC.exe) not found, cannot build the Windows installer")
		print("Inno Setup (ISCC.exe) not found: skipping the Windows installer, the zip is still built")
		return None

	plugin_dll = installed_dir.joinpath("lib", f"{PLUGIN_NAME}.dll")
	compile_installer(iscc, version, plugin_dll, release, installer_name)
	print(f"built installer {installer_path!r}, {installer_path.stat().st_size} bytes")
	return installer_path
