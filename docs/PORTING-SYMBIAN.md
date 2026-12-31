# Porting Venetium to Symbian

Venetium is Chromium 150 (Blink and V8). This is the same engine for Symbian^3
phones (Anna, Belle): ARM1176, ARMv6K with VFPv2, no Thumb-2, no NEON; 256 MB
of memory in the N8, E7 and C7, 512 MB in the 603, 700, 701 and 808.

## The idea

Symbian is not a system Chromium knows, and has next to nothing of what Chromium
takes for granted (`mmap`, futexes, `epoll`, zeroed pages at the first touch).
Teaching all of Chromium a new system would touch thousands of places. Instead:

- To Chromium it is a **Linux without a desktop** (`target_os = "linux"`,
  Ozone's headless platform, content_shell in one process).
- Its C library is **musl**, linked into the engine. musl calls the system in one
  way only, and here that is a function of whoever loaded the engine
  (`libc/vs_host.h`), not an instruction.
- The engine is **one image without imports**, position dependent, in two parts:
  what never changes (code, constants, C++'s tables of addresses, ICU's data,
  V8's snapshot, the resources), and what does. Symbian reads the first part from
  the disk page by page and drops it again when memory is short; only the
  second one is memory for good. `tools/image/e32.cpp` turns lld's ELF file into
  Symbian's format (a DLL).
- **`host/kernel`** answers the calls: memory over one range of addresses, futexes,
  descriptors, pipes, eventfd, epoll, memfd. It is made of some forty small
  functions (`vsk_port_*`).
- **`host/symbian`** makes these of EUSER (RChunk, RSemaphore, RThread), EFSRV and
  ESOCK. **`host/qemu`** makes them of Linux' own calls, so that the same kernel
  with the same engine runs on a PC, under `qemu-arm -cpu arm1176`.
- **The interface** is in the engine (`engine/venetium_symbian/shell`), as the iOS
  port's is, and is that port's: see below.
- **`app/venetium`** is a native Avkon program, and a thin one: it lays the
  interface's picture over the page's, hands on fingers and keys, and lends what only
  the phone has (its editor of text, its clipboard, its language). It and the engine
  talk through `shell/vs_app.h`.

## What Symbian does differently

| | |
|---|---|
| New pages of a chunk hold 0x03 | `TChunkCreateInfo::SetClearByte(0)` |
| No page comes at a first touch | what is mapped with a protection is backed at once; PartitionAlloc and V8 give memory back and ask for it again by calls (patches 0004, 0005) |
| Generated code lives in chunks of its own, which only grow | V8 puts all its code in one region (as on iOS 8), `VS_MAP_CODE` |
| The caches are told of new code by `User::IMB_Range` | V8's own `svc` went to the kernel directly: patch 0004 |
| No register for a thread's pointer that a program may set | every stack is a slot of 1 MB, aligned; the pointer is the slot's first word |
| A thread's stack is all there from its start | slots are backed only as far as the thread asked for |
| Names are found by the access point's servers | musl's `getaddrinfo` asks the host first (`VS_SYS_resolve`) |
| `RSemaphore::Wait(0)` waits for ever | never 0 |

## Memory and scrolling with 256 MB

Measured on a Nokia E7 (2026-12-30). A page may have some 130 MB there before the phone writes
memory to its flash, and reads it back at 3 to 7 MB a second.

- **A page that is left goes at once** (`v8_gc_for_context_dispose.cc`): V8 took what looked
  like an address on the stack for a use of the page, and swept bit by bit behind the next
  page's tasks. Now it is one precise collection, swept to the end, 50 ms after the page.
- **V8's young space** took 20 to 25 MB while a busy page's old space was marked in steps: 4 MB
  at most now (`Heap::ShouldExpandYoungGenerationOnSlowAllocation`), and 4 MB, not 32, while a
  finger is on the screen.
- **Limits by the screen, not by the RAM** (`vs_main.cc`): 12 MB of tiles, 8 MB of decoded
  images. Tiles are as wide as the screen; of two of 256 pixels the second was half empty.
- **host/kernel gives back what it can**: `MADV_DONTNEED` is decommit and commit (it wrote
  zeros, and fetched pages from the flash for that), a font's file is there once, and code's
  memory past the last code goes back.
- **Tiles are drawn a screen ahead** (`picture_layer_tiling_set.cc`), not 15 % of one: half of
  all pictures had blank parts while the processor was idle between two swipes.
- **A page is painted 3000 pixels around what is seen** (`features.cc`, Chromium has 4000).
  With 1000 four swipes on a page that was busy for ten seconds ended in the void, and no
  count of blank tiles told so: only a picture of the screen did.
- **Venetium-iOS' rules for its slowest devices** hold here too (`IS_IOS || VENETIUM_SYMBIAN`,
  with `base/ios/*.h`): a scroll does not wait for a busy page, scripts come last while a page
  moves (`VS_SYS_scrolling`), ornaments rest, a frame with blank parts is followed by a pause.
- **A script that is ended may be about to make a promise** (`script_promise_resolver.cc`):
  dzen.ru's `beforeunload` calls `fetch()`, and the whole browser ended.

What draws: the chip puts every frame together from tiles and shows it; the tiles' contents
(text, pictures) are the processor's. That is 4 to 20 % of a swipe's time, a frame's own
bookkeeping in cc and viz half of it.

- **The code that runs lies together** (`tools/code-order.py`, `tools/code-order.txt.xz`). An E7
  had 65 MB of the engine's 158 in its memory, half of all: 18 MB of it ran, strewn over 54 MB
  of pages. The list of what runs is made under qemu-arm (four scripts: a VK player, sites, a
  film, the interface), and the linker takes it as `--symbol-ordering-file`: 43 MB. Hot and
  cold as the iOS port's profile has them brought next to nothing. After great changes make
  the list anew; `state` says how much of the code is in the memory.
- **Scripts' texts are packed after 15 s**, not a minute (`parkable_string_manager.cc`), and the
  HTTP cache's base has 256 KB of its own for each part, not 2 MB.
- **Who holds the memory**: `--vs-heap` and `memory`, then `tools/heap.py`.

Open: the E7 reads its Chinese font (2.5 MB) at each start, not known for what; a page's own
tasks take up to 15 s on heavy sites.

To measure: `tests/pages/feed.html` (a busy feed) and `leave.html`; switches in
`E:\Venetium\flags`, one a line: `--vi-scrolls` (each scroll: pictures, blank parts, delay),
`--vi-scrolls=tiles` (each tile), `--vs-soon=100`, `--vs-let-go=50`. A line `memory` in
`do.txt` tells who holds the memory, `state` and every swipe how many pages came from the flash.
`VSRUN_MAPS=1` has the PC's kernel log every page taken and given back.

## The interface

It is that of Venetium for iOS on an iPhone (Chrome's for iOS in the days of iOS 6),
part for part: its `vi_*.mm` are the `vs_*.cc` here, with the same names, numbers and
words. UIKit is not there, so `vs_ui.h` has what of it the interface needs: views in a
tree, touches, lists that go on moving, animations, a line to type into. All of it is
drawn by Skia into one picture of the screen's size, clear where the page is seen, on
the browser's main thread.

- The picture's size is in pixels, the iOS port's numbers are in points: `P(44)`. A
  point is 1.2 pixels on a screen of 360 x 640 (300 points across; an iPhone has 320).
- `Root::Paint()` draws only what changed, gives the program the rows that are new and
  a list of the parts that are seen (the toolbar; or all, with a menu over the page).
  A toolbar that slides away is the same part shown at another place: nothing is drawn.
  Memory for rows that nobody sees goes back after 3 s: most of the time it is the
  toolbar's 53 of 640.
- A list that scrolls is moved in the picture, and only the strip that comes into sight
  is drawn (`Root::Shift`): 25 pictures a second on an E7, where all of it anew was 8.
- A question of the phone's own is asked of nobody: alerts and prompts of pages are the
  interface's too. Only text is typed into the phone's editor (`CEikEdwin`), which lies
  over the field for as long; the engine is told of each change. A page's field has such
  a line over the keyboard, what is typed is in the page at once, and the page is shown
  so much higher that the field is seen. Passwords go into the phone's own dialog, which
  hides them.
- Words: `L("...")` in the code, `l10n/*.strings` the 30 languages (the iOS port's, with
  what names iOS changed), `tools/make-l10n.py` makes the table and checks it.
- What the user has (settings, history, bookmarks, tabs) are text files in
  `C:\Data\Venetium\profile`, icons and pictures of sites in `sites` there.
- `tests/ui.sh` opens every screen once under qemu and saves pictures of them.

## Updates

`vs_update.cc` asks GitHub once a day for `releases/latest` of Venetium-Symbian. A newer
version is told of at every start until the phone has it, and is the first line of the
menu; "About Venetium" has a line to look for one at once. Nothing is fetched unasked.

- The package goes to the disk the user chooses (`X:\Venetium`), the browser itself always
  to C:, for only from there Symbian reads code page by page: the package names C: for each
  of its files, so the installer does not ask either. Room is looked for on both: the old
  engine and the new one are on C: together until the installer is done. Where there is too
  little, it says how much, and offers another disk, to clear the cache, or to try again.
- A download that broke off goes on where it was, in the next run too. The file gets its
  name (`.part` before) only when its SHA-256 is that of the release.
- `VS_APP_install` hands it to the phone's own installer, and the browser ends. The next
  start of the new version deletes the package.
- The version is `150.7871.222.N`, as in the ports to iOS and Windows 10 Mobile: Chromium's,
  and a number that every package counts up (`app/venetium/build-number.txt`,
  `tools/version.sh`). The program tells the engine its version (`--vs-version`). Symbian's
  own number of the package is `15.0(N)`: it has room for three, the first up to 127.
- `tools/make-release.sh NOTES.md` makes a release's files; `tests/update.sh` tries all of
  it under qemu, with a server that breaks off, knows no parts or has a damaged package.
  `--vs-update-url=...` in `flags` looks for a release elsewhere.

## Files, and what is on which disk

- **From the web** (`vs_downloads.cc`): Chromium's own downloads, with a delegate that asks
  first. They go to `X:\Downloads` (`C:\Data\Downloads`: of C: the phone's file manager
  shows `C:\Data` only), as `.part` until they are whole. What broke off goes on by itself.
  `VS_APP_open` has the phone's own program open a file, its installer a package.
- **To the web** (`vs_file_picker.cc`): the phone's folders as lists; what the page did not
  ask for (`accept`) is paler, but can be chosen.
- **The caches** (`CacheFolder()` in `vs_disks.cc`): on C:, or on the disk chosen in the
  settings, `X:\Venetium\Cache`. The next start moves there and deletes the old one. If
  that disk is away (a PC has it, by the cable), that run has its cache on C:.
- **What pages keep** (IndexedDB, Cache Storage) stays on C: and has 60 MB at most, 20 for
  one site: Chromium's four fifths of a disk would be all of a phone's C:.
- `tests/files.sh` tries all of it under qemu.

### Text that one types

The phone's own editor (`CEikEdwin`, `app/venetium/view.cpp`) has the text, for its keyboards, but
its window is one pixel: with the keyboard open Belle showed neither its caret nor what was chosen,
and touches did not come to it. `shell/vs_field.cc` draws the text, the caret and what is chosen, takes
the fingers (a tap puts the caret, a drag moves it or an end, a long or double touch takes a word) and
has the menu to cut, copy and paste. Both tell each other: `VS_DO_EDITED` and `VS_DO_EDIT_CHOSEN`,
`VS_APP_edit_choose`, `VS_APP_edit_paste`. What is changed in the middle of a page's field goes there
as that part alone. `tests/field.sh`.

### A page's lists

Blink draws the list of a `<select>` in a window of its own, which did not come up here. So it
goes the way of Android and iOS: `ChromeClientImpl::OpenPopupMenu` always takes `ExternalPopupMenu`,
and `RenderFrameHostImpl::ShowPopupMenu` hands the options to `shell/vs_select.cc`, which has
`Browser::ShowChoices` (`vs_menu.cc`) show them in the browser's own look. `tests/select.sh`.
Still missing: the window of `<input type=color>` and the suggestions of a `<datalist>`.

A file that grows is a trap here: Symbian fills it with whatever the disk held, so
`vsk_port_pwrite` writes zeros up to the place that is asked for. Two threads did that at
once in the file Blink puts its pictures' data away to (`DiskDataAllocator`), and one wrote
its zeros over the other's picture: its top was right, gray stripes below. Files grow under
one lock now; `tests/grow.sh` tries that code with threads, on a PC.

## Sound and films

**Sound** (`media/vs_sound.cc`, `CVsSound` in `app/venetium/media.cpp`): one stream of samples
for each of Chromium's, in a thread of its own, four parts of 2048 frames ahead. How much was
heard is what the device says (`Position()`): a film's pictures follow it. The keys at the
phone's side turn all of it up and down.

**Films** (`media/vs_film_decoder.cc`, `CVsFilm`): H.264 up to level 3.1 goes to the phone's own
decoder (DevVideo; on an E7 the graphics chip, Broadcom BCM2727) and comes back as planes. Those
are copied out of its slow memory by whole rows (`media/vs_film_copy.h`), and the thread that
shows films gives them to the chip as three textures, by a context of its own
(`FilmToChip`); viz has only their number (`shell/vs_film_pixels.h`), and a program in the chip
makes the colors and the size. FFmpeg is for what the phone will not have. VP9 and AV1 are off,
so that sites with several kinds choose H.264.

What that decoder wants, all of it found with `app/test/vsmedia.cpp` on an E7:

- **To know the film's size before it begins**: `GetHeaderInformationL` of the first picture and
  `ConfigureDecoderL`, after `SetOutputFormatL`. Else it takes 20 MB of the chip's 32 and 1.6 s;
  so 14 MB for 640x360, and 0.5 s. `-44` is: no room in the chip. Then the page's textures go
  while it begins (`g_with_room`).
- **Not to have to put pictures in order**: it loses each picture it should keep back, half of a
  film with B pictures, and soon stands still. `vs_h264_order.h` writes `num_reorder_frames` 0
  into the sequence's parameters; the pictures come as they were decoded, all of them, 50 to 56
  a second for 640x360, and are put in order by their times. `tests/h264.sh`.
- **Not to be stopped**: after `Stop()` and `Start()` nothing comes. After a seek it just goes on
  with the next key picture; what is left from before is known by its time.
- **Another picture after the last**, which else stays inside: the last one again.
- **To make large pictures smaller itself** (`EPpScale`, `SetScaleOptionsL`; `VsFilmFits`): that
  costs it nothing, and there is less to give. 720p on an E7: 23 pictures a second as they are,
  31 at 640x360, 38 at 544x306, 43 at 480x270. Straight to the screen it cannot.
- There is **one** decoder for all films. A film that is to be seen takes it from one that rests,
  which begins again from its last key picture when it plays.

Two traps that looked like a slow phone:

- **Silence is slow.** A fading sound becomes numbers so small (denormal) that ARM11 leaves them
  to the kernel: a sound thread took half of the processor, at the highest priority. The threads
  that count sound treat them as 0 (`PlatformThread::SetName`), and nobody measures loudness.
- **`shutdown()` of a socketpair** did nothing in `host/kernel`. Chromium ends its sound threads
  so: the thread of all films waited for ever, then the page. `where` among the commands of
  `app/venetium/remote.h` writes what every thread waits for; that is how it was found.

**When the program ends** films are closed first (`VsMediaLeave`), each by its own thread: one
that ends with the decoder open can leave the graphics chip, and with it the phone, standing.
That holds for a fall too. A thread of its own (`Watch` in `host/symbian/port.cpp`) hears of any
thread's panic, writes it into the log and ends the others quietly; before, the system said
"Application closed" of each of forty. The engine's library belongs to the process for that:
as the first thread's it went with it, and the code from under all the others.

**A player that is a heavy page** (VK: 28 of 33 s its film stood still) had 6 s of film ahead, and
fetched the next part for 12 to 16 s, all of it spent on reading memory back from the flash:
that was the code's place, above. The rest was the order of threads. Those of one priority take
turns of 20 ms, and a picture calls the chip several times: beside a page's scripts it took
160 ms to give one. So what shows pictures stands above the page; but no thread may stand above
Symbian's own sound server, whose clock a film goes by, nor the page above the pool's threads,
which send its requests and draw it (`vsk_port_thread_priority`). And who gives a picture to the
chip must not wait for it (`Flush`, not `Finish`): that was to wait for the page's drawing too.

**Beside a film an ARM11 has no rest at all**, and what stops a film is its page, which asks for
the next part too late. What helped, all of it at vk.ru:

- Memory, as code is read from the flash again where it is short: of a film 5 MB are kept, not
  30 (`demuxer_memory_limit_default.cc`); V8 collects array buffers after 4 MB of new ones, not
  64 (`Heap::AllocateExternalBackingStore`): a player left 20 MB of copies in 50 s.
- Fewer pixels: a film in an upright screen comes from the decoder 360 wide (`VsFilmFits`), and
  anew in another size when the phone is turned.
- 30 beats a second for a film of 25 pictures, not 60 (`frame_interval_matchers.cc`); the film's
  time is told to the page once a second, not four times (`html_media_element.cc`).
- While less than 16 s of the film are there every second picture is passed over
  (`media/vs_film_stock.h`), until there are 24.
- 1 s of sound ahead (`audio_renderer_algorithm.cc`).
- A touch puts the page first for 3 s (`VsPageFirst`): taps waited 5 to 8 s, and "whole screen" is
  refused after 5 (10 here).
- What has a filter, a shadow under a button, is drawn by the processor by itself, and no longer
  all of the frame with it (`SoftwareRenderer::DrawFilteredOnScreen`, `tests/pages/filter.html`).

On an E7, 2026-12-31: VK at 360p and at 720p 28 to 30 pictures a second, for a minute or so
between short stops. Rutube at 480p, the least it has for many films: 50 s from what it has
fetched before, then 4 s of film in 7.5: more than this processor can do.

VK's player takes no quality larger than 1.3 times its box: 240p on an upright phone, 360p on a
lying one. More is to be had by its own menu.

Boxes within boxes are pictures of their own within a frame (render passes): the chip draws those
into textures (`Screen::BeginOwn`), and gives them back where the processor has to go on
(`tests/pages/nested.html`). Round corners are cut by the chip too (`Screen::SetRound`): players are mostly within some, and a
frame with anything the chip cannot do is drawn by the processor whole.

`tests/media.sh` plays films and sound under qemu, with a stand-in that is as particular as the
phone's decoder; `tests/pages/round.html` is for the phone.

## Without a phone

```bash
tools/vs tools/build-vsrun.sh
VSRUN_KERNEL=own qemu-arm -cpu arm1176 ~/vs/vsrun IMAGE [ARGUMENTS...]
```

`VSRUN_KERNEL=own` puts `host/kernel` in between, as on a phone; without it the
engine's calls go to Linux as they are, which tells whether a fault is the
engine's or the kernel's. `VSRUN_FREE_MB` is how much memory there is,
`VSRUN_TRACE=1` writes the calls that fail.

`tools/build-test-sis.sh` makes `out/vstest.sis`: `tests/libc-test.c` as an engine
image and a small program that runs it on a phone.
