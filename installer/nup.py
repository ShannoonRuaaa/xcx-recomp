""".nup: one unencrypted file holding the game, its updates and its add-on content, read in place without keys.

A .nup (the NUP container, github.com/a55uka/nup, SPEC.md "NUP - NX Package Format") stores each package (the base
game, an update, an add-on) as a tree of exefs/ and romfs/ files, each file raw or one zstd frame. The setup reads it
as an extracted game (installer/extracted.py): the ExeFS of the newest update (else the base game's) is written to the
temp folder and checked by hash, the RomFS is the base game's files with each update's laid over them in version order
(SPEC.md, Appendix A, "Update layering") and goes through the loose-file check and packing, and each add-on's RomFS
is written to aoc/<index>/ (installer/steps.py Dlc).

Format: the specification above; this is our own code. Every offset and size is checked against the file before it is
used, the table of contents against its SHA-256, and file names are refused when they could leave a folder.
"""
import hashlib
import re
import struct
from pathlib import Path

MAGIC = b'NUP\x01'
TOC_MAGIC = b'TOC\x01'
HEADER = 0x80
SUPER = struct.Struct('<4sHHQQ32sQQII16s32s')          # the superblock, 0x80 bytes
TOC_HEAD = struct.Struct('<4sIQQQQQ')                   # 0x30
PACKAGE = struct.Struct('<QIIIIBBHIQI20s')              # 0x40
DIR = struct.Struct('<IIIIQ')                           # 0x18
FILE = struct.Struct('<IIQQQ32sBBH12s')                 # 0x50
NO_DIR = 0xFFFFFFFF
BASE, UPDATE, ADDON = 0, 1, 2   # package kinds; 3 and 4 are reserved and left unread
LAST_KIND = 4
RAW, ZSTD = 0, 1
DEVICE = re.compile(r'(con|prn|aux|nul|com\d|lpt\d) *(\.|$)', re.IGNORECASE)
UNWRITABLE = re.compile(r'[<>"|?*\x00-\x1f]')
ALIGN = 16
CHUNK = 1 << 22
MAX_DEPTH = 64
MAX_TOC = 1 << 28        # far more than any game needs; it is read into memory
MAX_EXEFS = 1 << 30      # written to the temp folder before anything can tell whether it is the right game
MAX_PACKAGES = 256       # of this game: each one's tree is walked


class NupError(ValueError):
    pass


class OtherGame(NupError):
    """A sound package without the program of the game asked for. parts: it holds other packages of that game, such as
    its add-on content."""

    def __init__(self, message, parts):
        super().__init__(message)
        self.parts = parts


def require(ok, message):
    if not ok:
        raise NupError(message)


def is_nup(path):
    """Whether path is a file that starts like a .nup, whatever its name."""
    try:
        path = Path(path)
        if not path.is_file():
            return False
        with path.open('rb') as f:
            return f.read(4) == MAGIC
    except OSError:
        return False


class Stat:
    def __init__(self, size):
        self.st_size = size


class Member:
    """One file in the package. stat() and open('rb') as a Path's, so installer/extracted.py checks and packs it like
    a loose file."""

    def __init__(self, nup, name, size, offset, stored, digest, codec):
        self.nup, self.name, self.size = nup, name, size
        self.offset, self.stored, self.codec = offset, stored, codec
        self.sha256 = digest   # of the uncompressed content

    def __str__(self):   # in messages, where a loose file shows its path
        return f'{self.nup}: {self.name}'

    def stat(self):
        return Stat(self.size)

    def open(self, mode='rb'):
        require(mode == 'rb', 'a .nup member opens only for reading')
        return MemberReader(self)


class MemberReader:
    """Reads one member's bytes: a raw extent as it is, a zstd one decompressed as it streams."""

    def __init__(self, member):
        self.m = member
        self.f = open(member.nup, 'rb')
        self.f.seek(member.offset)
        self.left_in, self.left_out = member.stored, member.size
        self.decomp = None
        if member.codec == ZSTD and member.size:
            import compression.zstd as zstd   # Python 3.14; both release packages carry it
            self.decomp = zstd.ZstdDecompressor()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def close(self):
        self.f.close()

    def take(self, n):
        piece = self.f.read(min(n, self.left_in))
        require(len(piece) == min(n, self.left_in), f'{self.m.name}: the file ends inside its data')
        self.left_in -= len(piece)
        return piece

    def read(self, n=-1):
        if n is None or n < 0:
            n = self.left_out
        n = min(n, self.left_out)
        if not n:
            return b''
        if self.decomp is None:
            out = self.take(n)
        else:
            out = bytearray()
            while len(out) < n:
                require(not self.decomp.eof, f'{self.m.name}: the zstd frame ends before the file does')
                data = self.take(CHUNK) if self.decomp.needs_input else b''
                require(data or not self.decomp.needs_input, f'{self.m.name}: the zstd frame is cut short')
                try:
                    out += self.decomp.decompress(data, max_length=n - len(out))
                except Exception as e:   # compression.zstd.ZstdError
                    raise NupError(f'{self.m.name}: the zstd data is damaged ({e})') from None
            out = bytes(out)
        self.left_out -= len(out)
        return out


def safe_name(raw):
    """A file or folder name as text. NupError for one that is empty, '.', '..' or holds a separator or a colon (on
    Windows a drive or an alternate data stream): names are labels (SPEC.md 6.1), and these are written under aoc/ as
    folders and files."""
    try:
        name = raw.decode('utf-8')
    except UnicodeDecodeError:
        raise NupError('a name is not UTF-8') from None
    require(name not in ('', '.', '..') and not any(c in name for c in '/\\:\0'), f'bad name {name!r}')
    # Windows opens a device for these and drops a trailing dot or space: the file would not be where it says
    require(name == name.rstrip('. ') and not DEVICE.match(name), f'bad name {name!r}')
    return name


class Package:
    """The table of contents of a .nup, checked: packages (title_id, kind, version, the exefs and romfs dirs) and
    the tree of each. NupError when the file is damaged, cut short or of a newer format."""

    def __init__(self, path):
        self.path = Path(path)
        size = self.path.stat().st_size
        with self.path.open('rb') as f:
            head = f.read(HEADER)
            require(len(head) == HEADER, 'shorter than its header')
            (magic, header_size, _, toc_offset, toc_size, toc_sha, blob_offset, file_size, count, flags, _,
             _) = SUPER.unpack(head)
            require(magic == MAGIC, 'not a .nup of format 1')
            require(header_size >= HEADER and toc_offset == header_size, 'bad header size')
            require(flags == 0, f'unknown flags {flags:#x}')
            require(file_size == size, f'the file is {size} bytes, its header says {file_size}')
            require(blob_offset % ALIGN == 0 and toc_offset + toc_size <= blob_offset <= file_size,
                    'bad table of contents bounds')
            require(count >= 1, 'no packages')
            require(toc_size <= MAX_TOC, 'its table of contents is too large')
            f.seek(toc_offset)
            toc = f.read(toc_size)
        require(len(toc) == toc_size and hashlib.sha256(toc).digest() == toc_sha,
                'its table of contents fails its SHA-256')
        require(toc_size >= TOC_HEAD.size, 'its table of contents is too short')
        magic, toc_count, dirs, files, pool_off, pool_size, _ = TOC_HEAD.unpack_from(toc, 0)
        require(magic == TOC_MAGIC and toc_count == count, 'bad table of contents')
        pos = TOC_HEAD.size
        end = pos + count * PACKAGE.size + dirs * DIR.size + files * FILE.size
        require(end <= pool_off and pool_off + pool_size <= toc_size and (pool_off - end) % 4 == 0,
                'bad table of contents layout')
        pool = toc[pool_off:pool_off + pool_size]

        def text(off, ln):
            require(off + ln <= len(pool), 'a name lies outside the string pool')
            return pool[off:off + ln]

        self.packages = []
        for _ in range(count):
            title_id, root, exefs, romfs, version, kind, _, _, _, _, _, _ = PACKAGE.unpack_from(toc, pos)
            pos += PACKAGE.size
            require(kind <= LAST_KIND, f'unknown package kind {kind}')
            for d in (exefs, romfs):
                require(d == NO_DIR or d < dirs, 'a package names a folder that is not there')
            require(root < dirs, 'a package names a folder that is not there')
            self.packages.append({'title_id': title_id, 'kind': kind, 'version': version, 'exefs': exefs,
                                  'romfs': romfs})
        self.dirs = []
        for _ in range(dirs):
            off, ln, first, n, _ = DIR.unpack_from(toc, pos)
            pos += DIR.size
            self.dirs.append((text(off, ln), first, n))
        self.files = []
        for _ in range(files):
            off, ln, fsize, eoff, esize, digest, codec, _, _, _ = FILE.unpack_from(toc, pos)
            pos += FILE.size
            name = text(off, ln)
            require(codec in (RAW, ZSTD), f'unknown codec {codec}')
            if fsize:
                require(eoff >= blob_offset and eoff % ALIGN == 0 and eoff + esize <= file_size,
                        f'the data of {name!r} lies outside the file')
                require(codec != RAW or esize == fsize, f'the size of {name!r} does not match')
            self.files.append((name, fsize, eoff, esize, digest, codec))
        self.children = struct.unpack_from(f'<{(pool_off - pos) // 4}I', toc, pos)
        for name, first, n in self.dirs:
            require(first + n <= len(self.children), f'the folder {name!r} runs past the table')

    def tree(self, index, prefix='', depth=0, seen=None):
        """{path: Member} of every file under the folder at index, the paths relative to it with '/'. A folder has one
        place in a tree, and its entries are its own: a small file could otherwise unfold without end."""
        seen = [set(), 0] if seen is None else seen   # the folders so far, and how many entries they had
        require(depth < MAX_DEPTH, 'folders nested too deep')
        require(index not in seen[0], 'a folder is listed twice')
        seen[0].add(index)
        out = {}
        _, first, n = self.dirs[index]
        seen[1] += n
        require(seen[1] <= len(self.children), 'folders share their entries')
        for node in self.children[first:first + n]:
            if node < len(self.dirs):
                name = safe_name(self.dirs[node][0])
                out.update(self.tree(node, f'{prefix}{name}/', depth + 1, seen))
            else:
                require(node - len(self.dirs) < len(self.files), 'a folder names a file that is not there')
                raw, size, offset, stored, digest, codec = self.files[node - len(self.dirs)]
                name = safe_name(raw)
                out[prefix + name] = Member(self.path, prefix + name, size, offset, stored, digest, codec)
        return out


def game(path, app_id):
    """The game in the .nup at path: {'exefs': {name: Member}, 'romfs': {path: Member}, 'aoc': {title id (16 hex
    digits): {path: Member}}, 'versions': the update versions it holds}. The ExeFS is the newest update's, else the
    base game's; the RomFS is the base game's with each update's laid over it, oldest first. Packages of other games
    are left out. NupError when the file is damaged, OtherGame when it holds no program of app_id."""
    pkg = Package(path)
    family = app_id & ~0xFFF   # the base game, its update (+0x800) and its add-on content (+0x1000 + index)
    own = [p for p in pkg.packages if p['title_id'] & ~0xFFF == family or (p['title_id'] - 0x1000) & ~0xFFF == family]
    require(len(own) <= MAX_PACKAGES, 'too many packages')
    own.sort(key=lambda p: p['version'])   # of two versions of an add-on the newest counts
    program = [p for p in own if p['kind'] in (BASE, UPDATE) and p['title_id'] & ~0xFFF == family]
    program.sort(key=lambda p: (p['kind'], p['version']))   # base first, then the updates oldest first
    exefs = [p for p in program if p['exefs'] != NO_DIR]
    if not exefs:
        raise OtherGame(f'it holds no program of {app_id:016X}', parts=bool(own))
    romfs = {}
    for p in program:
        if p['romfs'] != NO_DIR:
            romfs.update(pkg.tree(p['romfs']))
    aoc = {}
    for p in own:
        if p['kind'] == ADDON and p['romfs'] != NO_DIR:
            aoc[f'{p["title_id"]:016X}'] = pkg.tree(p['romfs'])
    code = pkg.tree(exefs[-1]['exefs'])
    require(sum(m.size for m in code.values()) <= MAX_EXEFS, 'its program is too large')
    return {'exefs': code, 'romfs': romfs, 'aoc': aoc,
            'versions': [p['version'] for p in program if p['kind'] == UPDATE]}


def write_tree(files, out, progress=None):
    """Write {path: Member} under out, folders made as needed. NupError when a file fails its SHA-256: add-on content has
    no other check, and for a name Windows cannot write or takes for another one's, before anything is written."""
    require(len({path.casefold() for path in files}) == len(files), 'two names differ only in case')
    for path in files:
        require(all(len(part.encode()) <= 255 and not UNWRITABLE.search(part) for part in path.split('/')), f'bad name {path!r}')
    total, done = sum(m.size for m in files.values()), 0
    for path, member in sorted(files.items()):
        target = out.joinpath(*path.split('/'))
        target.parent.mkdir(parents=True, exist_ok=True)
        h = hashlib.sha256()
        with member.open('rb') as r, target.open('wb') as w:
            while piece := r.read(CHUNK):
                w.write(piece)
                h.update(piece)
                done += len(piece)
                if progress:
                    progress(done, total)
        require(h.digest() == member.sha256, f'{path}: fails its SHA-256')
