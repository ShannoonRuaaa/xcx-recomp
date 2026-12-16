"""Crash reports: a freeze writes crash.txt with every thread's place, and the game recovers.

XCX_CRASH_TEST=<present>:freeze stops presenting frames for 25 s at that present (runtime/boot.c), the way a hang
would. The freeze watch writes crash.txt (docs/crash-reports.md) after the freeze_report delay (15 s by default), and
the game logs the recovery when frames come again. The run's crash.txt lands beside its log, in the run folder.
A crash that ends the game without a report (fail-fast, killed) needs a second run to find it: not here yet.
"""
import re
import sys

from run_suite import log_lines

UNITS = [
    dict(name='freeze', tier='smoke', start='fresh-prologue',
         about='a 25 s freeze writes crash.txt with the threads and the log tail; the game recovers',
         plan='title Crash report test\nnomenu\nworld 8\nscriptdone 1\nwait 2400\n',
         env={'XCX_CRASH_TEST': '2400:freeze'},
         expect=[r'crash test: no present for 25 s', r'freeze: no frame for \d+ s; a report is in',
                 r'freeze: frames presented again, recovered after \d+ s'],
         reject=[r'\bFATAL\b', r'unhandled exception'],
         tags=r'(?i)crash|freeze|bug_report|boot\.c|main\.c|plat_'),
]


def judge(runs):
    run = runs.get('freeze')
    if run is None:
        return []
    report = run / 'crash.txt'
    if not report.is_file():
        return ['freeze: no crash.txt beside the log']
    t = report.read_text(encoding='utf-8', errors='replace').splitlines()
    f = []

    def has(pattern, at_least=1):
        return sum(bool(re.search(pattern, ln)) for ln in t) >= at_least

    if not has(r'^Kind: freeze$'):
        f.append('crash.txt is not of kind freeze')
    secs = next((int(m.group(1)) for ln in t if (m := re.match(r'^FREEZE: no frame presented for (\d+) s', ln))), None)
    if secs is None or not 15 <= secs <= 20:
        f.append(f'the report came after {secs} s without a frame, expected 15 to 20 (freeze_report = 15)')
    if not has(r'^  thread 0x[0-9a-f]+', 2):
        f.append('fewer than two guest threads listed')
    if not (has(r'^    pc \S') and has(r'^    lr \S')):
        f.append('no pc / lr lines for the threads')
    if not has(r'^  thread 0x[0-9a-f]+ \((render|main)\)'):
        f.append('neither the main nor the render thread is named')
    if not has(r'^ \S.* \(thread \d+\)', 3):
        f.append('fewer than three host threads listed')
    # Windows reads each host thread's stack; Linux lists them by name only (docs/crash-reports.md)
    if sys.platform == 'win32' and not has(r'^  host frame +\d+: ', 3):
        f.append("fewer than three frames of the host threads' stacks")
    if 'The last lines of the log before the report:' not in t:
        f.append('no log tail')
    else:
        i = t.index('The last lines of the log before the report:')
        end = next((j for j in range(i, len(t)) if t[j].startswith('Recovered after')), len(t))
        tail = t[i + 1:end]
        if sum(ln.startswith('[host] ') for ln in tail) < 40:
            f.append('the log tail has fewer than 40 lines')
        if any(re.match(r'^  host frame|^FREEZE:|^ \S.* \(thread \d+\)', ln) for ln in tail):
            f.append('the log tail holds lines of the report itself')
    rec = next((int(m.group(1)) for ln in t if (m := re.match(r'^Recovered after (\d+) s', ln))), None)
    if rec is None or not 24 <= rec <= 30:
        f.append(f'recovered after {rec} s, expected 24 to 30 (a 25 s freeze)')
    return [f'freeze: {x}' for x in f]
