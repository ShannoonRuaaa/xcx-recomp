import sys
from pathlib import Path

try:
    from installer.cli import main
    sys.exit(main())
except Exception:   # a file of the release is missing, cut short or another release's
    from installer import whole
    bad = whole.problems(Path(__file__).resolve().parent.parent)
    if not bad:
        raise
    lines = '--progress-lines' in sys.argv
    try:
        from installer.events import Reporter
        Reporter(lines=lines).error('check.release_incomplete', {'paths': whole.named(bad)})
    except Exception:   # one of the files the message needs
        print(('error: ' if lines else '') + whole.message(bad), flush=True)
    sys.exit(1)
