"""The package is read-only. Optional resources belong to the current user."""
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CATALOG = ROOT / 'catalog' if (ROOT / 'catalog').is_dir() else ROOT.parent / 'packaging'
DICTS = ROOT / 'dictionaries' if (ROOT / 'dictionaries').is_dir() else ROOT.parent / 'dictionaries'
base = Path(os.environ.get('XDG_DATA_HOME', ''))
DATA = (base if base.is_absolute() else Path.home()/'.local/share') / 'doubao-arch'
ASSETS = DATA / 'assets'
config = Path(os.environ.get('XDG_CONFIG_HOME', ''))
CONFIG_HOME = config if config.is_absolute() else Path.home()/'.config'


def asset(name):
    """Prefer user downloads, while continuing to use older local installations."""
    user = ASSETS / name
    legacy = ROOT / name
    return user if user.exists() or not legacy.exists() else legacy


def preview_available():
    import importlib.util
    return ((asset('stream/zh')/'model.int8.onnx').is_file()
            and (asset('stream/zh')/'tokens.txt').is_file()
            and ((ROOT/'stream/python/sherpa_onnx').is_dir()
                 or importlib.util.find_spec('sherpa_onnx') is not None))
