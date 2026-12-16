# The game's file reads

How the game reads files in the background, and the two bugs around it that the recomp corrects (2.0.0 only).

## Jobs

A read is started by `main+0x13b8550`. It returns a job from a fixed pool in the file system's state: the job holds
the file's name (`+0x94`), its state, the buffer and its listener (`+0x60`), the object that is told when the read
ends. When a read has ended and its listener was told, the job is free and the next read can get it. `main+0x13a0790`
cancels the read of a job: the listener is removed and is told nothing.

Menu pages use a request table (`main+0x924db0`). A page's layout names other layouts and textures, and the page loads
them one after another, each when the one before it has arrived. Nothing limits how long it waits.

## The wrong cancel

Another reader keeps one holder object per file (step `main+0x31aa04`, destructor `main+0x31a980`). The holder notes
its read's job at `+0x18` and cancels that job when nobody uses the file any more. It forgets the job when the read
succeeded, but not when the read failed. Some of its files are optional and do not exist, so a few holders keep the
address of a free job in every start.

They are let go while the game leaves the title screen, when it also reads the layouts the menu pages share. If one of
those reads has the same job by then, the holder cancels it. The layout never arrives, and the first page that needs
it never appears and takes no button: the game has to be closed. It is a matter of timing, so most starts are fine.

## The correction

`runtime/file_cancel.c` looks at the job in every step of the holder and in its destructor. A job says whether it is
in use (`+0x1f8`), and the holder is the listener of its own read. So a job that is free or has another listener is
not the holder's any more, and the holder forgets it. With no job to cancel it is let go a few steps later, like a
holder whose read succeeded. The log names the first eight jobs that another read had by then (`file cancel: ...`).
There is no setting. `recomp/file_cancel.py` adds the two calls and checks the build; another version of the game is
left as it is.

Over a hundred other places in the game cancel reads through the same function. It gets only the job, not who asks, so
it cannot tell whose read it is. They are left as they are.

## Layout files freed under their nodes

Loaded files sit in a cache with a reference count per file (entries of 0x128 bytes from `+0x388` of the cache: the
file's memory at `+0x110`, the count at `+0x120`). `main+0x924af0` takes one reference away, or with entry -1 lets go
of every entry. After the last reference the entry gets a countdown, and its memory is freed on the seventh cache
update after that (`main+0x924c80`, from the cache's per-frame update `main+0x927e10`).

A layout node (vtable `main+0x1c94318`, set up by `main+0xa2f7ec`) takes no reference. It keeps its layout file's
address at `+0xe0`, and the records its resource points to are inside the file, which every draw reads
(`main+0xa310a0`); on its first draw `main+0xa31e20` sizes the node's per-frame buffers by the file's record count. The
reference belongs to the load request that made the node. A request let go early drops it in its destructor
(`main+0x91bf54`), and its nodes are normally destroyed with it.

During character creation, a press that lands at the wrong moment leaves two nodes of such a request alive and hidden.
What keeps them alive was not traced. Their file is freed and its memory goes to the next file. A minute later, in the
scene after the name box, they draw for the first time: the record count comes from the other file's bytes, and the
game crashes writing their matrices (`main+0xa2ab38`, `main+0xa2c710` or `main+0xa31e20`, through a garbage pointer).
Whether it happens depends on where presses land in the loads, so most new games are fine.

`runtime/layout_files.c` gives those nodes the reference they never took. Hooks on the node's setup and destructor
count the live nodes of each file. When `main+0x924af0` would take the last reference of a file that live nodes still
use, the call is kept back; the cache's next update after the last of them is destroyed makes it, through the game's
own function. Files whose nodes are gone first (a request that ends normally) are not affected. A release of every
entry, or a release more than the game took for a held file, goes ahead as the game makes it, and the file is no
longer held. Held files stay in memory as long as their nodes: 32 to 63 at once at the start of character creation in
our runs. At most 256 are held; past that a release goes ahead as the game makes it, and the log says so once.

The log gives the entry numbers of the first eight files held (`layout files: the last reference to file entry ...`)
and the number held at once each time it reaches 16, 32, 64, 128 or 256. The cost is a hash table insert at each
node's setup and a removal at its destruction, a lookup at each release of a last reference, and one atomic load per
frame while no held file is due. Two limits are accepted: the count is read before the lock the game takes in
`main+0x924af0`, so two threads dropping a file's last two references at once let it go unprotected, as the game does;
and a node freed without its destructor (none was seen) would keep its file held until the cache lets go of every
entry. There is no setting. `recomp/layout_files.py` adds the four calls and checks the build; another version of the
game is left as it is.
