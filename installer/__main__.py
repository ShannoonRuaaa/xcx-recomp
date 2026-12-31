import sys
from pathlib import Path

try:
    from installer.cli import main
except (ImportError, SyntaxError):   # a file of the release is missing, or was cut short
    from installer import whole
    bad = whole.problems(Path(__file__).resolve().parent.parent)
    if not bad:
        raise
    from installer.events import Reporter
    Reporter(lines='--progress-lines' in sys.argv).error('check.release_incomplete', {'paths': whole.named(bad)})
    sys.exit(1)

sys.exit(main())
