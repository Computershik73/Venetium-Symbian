# Venetium-Symbian

**Author of the Symbian port: [Computershik](https://github.com/Computershik73)** ·
Telegram channel: **[@cmplog](https://t.me/cmplog)** ·
[4PDA](https://4pda.to/forum/index.php?showuser=4458524) ·
[Support the project](https://pay.cloudtips.ru/p/83821e32)

**Venetium for Symbian Belle and Anna**: Chromium 150 (Blink and V8, not the
system's WebKit) for Nokia phones with Symbian^3 — a browser of today on phones
of 2010 to 2012. It is [Venetium](https://github.com/hamed7ir/venetium)
(Chromium for 32-bit ARM Windows tablets) brought to Symbian, after
[Venetium-iOS](https://github.com/Computershik73/Venetium-iOS) and
[venetium-w10m](https://github.com/Computershik73/venetium-w10m), with the
interface of the iOS port: Chrome for iOS as it was on iOS 6.

> **Status: early.** It has run on one phone so far, a Nokia E7 (Symbian Belle
> Refresh, 256 MB of memory, one ARMv6 core). There Wikipedia, habr.com, 4pda.to,
> ixbt.com, Hacker News and today's reddit.com open and scroll. Symbian Anna and
> other phones have not been tried: how it does on yours is worth telling, in the
> [Telegram channel](https://t.me/cmplog) or in the
> [issues](https://github.com/Computershik73/Venetium-Symbian/issues).

![Venetium on a Nokia E7: the new tab page, reddit.com, Wikipedia, the address bar, the tabs, the menu, a link's menu, typing into a page, the settings, the black theme](docs/screenshots.png)

*On a Nokia E7: a new tab, Reddit, Wikipedia, the address bar, the tabs; the menu, a link's menu, typing into a page, the settings, the black theme.*

## What it does

- **Chrome's interface**: tabs as a stack of cards; an address bar that takes
  addresses and words to search for, with suggestions; a new tab page with the
  sites visited most; bookmarks, history, recent tabs, find in page, desktop
  site, share; settings, a black theme, the address bar at the bottom.
- **30 interface languages**, the phone's or one chosen.
- **Blink and V8 with its JIT** on an ARMv6 processor (no NEON, no Thumb-2).
- **The graphics chip** puts the pages together (OpenGL ES 2.0).
- **A built-in ad and tracker blocker** (EasyList and EasyPrivacy).
- **Certificates** checked with the Chrome Root Store.
- **Downloads** to the disk one chooses, opened by the phone's own programs; **files of
  the phone's** for pages that ask for one.
- **Sound and videos**: H.264 is unpacked, made to fit the screen and drawn by the phone's
  graphics chip: 28 to 30 pictures a second at 360p and at 720p in VK's player on a Nokia
  E7; the keys at its side are for the volume.
- **Updates from here**: a newer release is told of at each start, fetched only
  when one says so, to the disk one chooses, compared with its SHA-256, and given
  to the phone's own installer.

## Install

- A phone with Symbian Belle (or Anna, not tried) that installs **unsigned**
  packages; or sign the package with a certificate of your own.
- **105 MB free on disk C:**. Venetium is installed there and nowhere else:
  Symbian reads a program's code piece by piece from C: only, and from any other
  disk all of it would have to fit into the memory. An update needs as much once
  more while it is installed: the old version goes last.
- `Venetium_….sis` from the [releases](https://github.com/Computershik73/Venetium-Symbian/releases).

Tabs, history and settings are in `C:\Data\Venetium`, the log is
`E:\Venetium\venetium.log` (Settings → *Log* shows and copies it).

## Known problems

- **Videos**: H.264 up to 720p only, which most sites have; no VP9 or AV1. The phone's processor
  is fully busy beside a video: VK's player still stops for a few seconds now and then, and
  Rutube's at 480p stops often once it has shown what was fetched before.
- **No WebAssembly**, and no passwords are kept (sign-ins are).
- **Heavy pages take their time**: habr.com some 40 s, and a page has about 130 MB
  before the phone writes memory to its flash.
- **Some pages hang** on the phone: github.com's page of Chromium's sources does.
  The interface goes on, the page does not come; end Venetium with menu → *Exit*.
- Sites that let only browsers pass that prove themselves (3dnews.ru) may stay empty.

## Building

On a PC with WSL 2, over a Chromium 150.0.7871.222 tree with the patches of
[Venetium-iOS](https://github.com/Computershik73/Venetium-iOS), which stays as it
is: `tools/vs` lays this port's changes over it (`patches/`,
`engine/venetium_symbian`). `tools/build-libc.sh` (musl 1.2.6), `tools/gen.sh`,
`tools/ninja.sh venetium_engine`, `tools/build-sis.sh`; paths and tools are named in
`tools/env.sh`. For the program around the engine it takes Symbian^3's SDK and a GCC
for Symbian. `tests/` runs engine and interface without a phone, under
`qemu-arm -cpu arm1176`.

[docs/PORTING-SYMBIAN.md](docs/PORTING-SYMBIAN.md) tells how it works and why.

## Author and credits

**Venetium for Symbian is made by Computershik**: the port of the engine, the program
around it and the interface on Symbian. News of it and of the ports to iOS and Windows 10
Mobile are in the Telegram channel.

- [Telegram channel @cmplog](https://t.me/cmplog)
- [Profile on 4PDA](https://4pda.to/forum/index.php?showuser=4458524)
- [Support the project](https://pay.cloudtips.ru/p/83821e32) (within the CIS for now; from elsewhere, send a message to
  the Telegram channel)

It is built on [Venetium](https://github.com/hamed7ir/venetium) by hamed7ir, Chromium for
Windows 10 on 32-bit ARM; Chromium by The Chromium Authors; musl by Rich Felker and
others; EasyList and EasyPrivacy by their authors.

## License

[GPL-3.0](LICENSE). The patches in `patches/` change Chromium's and musl's files, and
like them are under their licenses.
