"""Not Powerful Translator (Python / PySide6 6.12) entry point."""

from pathlib import Path
import sys

_APP_ROOT = str(Path(__file__).resolve().parent)
if _APP_ROOT not in sys.path:
    sys.path.insert(0, _APP_ROOT)

from ui.main_window import main  # noqa: E402

if __name__ == "__main__":
    main()
