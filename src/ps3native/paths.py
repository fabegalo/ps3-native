"""Version and the user data root shared by the CLI, sessions and packages."""
import os
import sys
from pathlib import Path


def version(root):
    """VERSION where CI or a package wrote it, else the version computed from Conventional Commits, marked -dev."""
    sys.path.insert(0, str(Path(root) / 'scripts'))  # a package's embedded Python ignores other folders (._pth)
    from compute_version import current
    return current(root)


def data_dir(root):
    """PS3_NATIVE_DATA_DIR, else a package's per-user folder (as the launcher's Qt
    GenericDataLocation/ps3-native), else <root>/.local for a source checkout."""
    chosen = os.environ.get('PS3_NATIVE_DATA_DIR')
    if chosen:
        return Path(chosen).absolute()
    if not (Path(root) / 'package-manifest.json').is_file():
        return Path(root) / '.local'
    if os.name == 'nt':
        base = Path(os.environ.get('LOCALAPPDATA') or Path.home() / 'AppData/Local')
    elif sys.platform == 'darwin':
        base = Path.home() / 'Library/Application Support'
    else:
        base = Path(os.environ.get('XDG_DATA_HOME') or Path.home() / '.local/share')
    return base / 'ps3-native'
