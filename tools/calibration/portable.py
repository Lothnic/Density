"""Per-OS data directory and FFmpeg lookup. Linux behaviour is unchanged."""
from pathlib import Path
import os, shutil, sys

root = Path(__file__).resolve().parents[2]


def data_dir():
    """Base folder for user data: %LOCALAPPDATA% (or %APPDATA%), ~/Library/Application Support, or XDG."""
    if sys.platform == 'win32':
        base = os.environ.get('LOCALAPPDATA') or os.environ.get('APPDATA')
        return Path(base) if base else Path.home() / 'AppData' / 'Local'
    if sys.platform == 'darwin':
        return Path.home() / 'Library' / 'Application Support'
    return Path(os.environ.get('XDG_DATA_HOME') or Path.home() / '.local' / 'share')


def tool(name):
    """Bundled bin/<name>[.exe] first, then PATH. Falls back to the bare name so errors still read clearly."""
    exe = name + ('.exe' if sys.platform == 'win32' else '')
    bundled = root / 'bin' / exe
    if bundled.is_file() and os.access(bundled, os.X_OK):
        return str(bundled)
    return shutil.which(name) or name
