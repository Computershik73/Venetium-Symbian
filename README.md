# Venetium-Symbian

**Venetium for Symbian Belle and Anna**: Chromium 150 (Blink and V8, not the
system's WebKit) for Nokia phones with Symbian^3 — a browser of today on phones
of 2010 to 2012. It is [Venetium](https://github.com/hamed7ir/venetium)
(Chromium for 32-bit ARM Windows tablets) brought to Symbian, after
[Venetium-iOS](https://github.com/Computershik73/Venetium-iOS) and
[venetium-w10m](https://github.com/Computershik73/venetium-w10m), with the
interface of the iOS port.

> **Status: early.** It runs on one phone so far, a Nokia E7 (Symbian Belle
> Refresh, 256 MB of memory, one ARMv6 core). Symbian Anna and other phones have
> not been tried yet. There is no package to download yet.

## What it does

- Chrome's interface of the iOS 6 days: tabs as a stack of cards, an address bar
  that searches and suggests, a new tab page with the sites visited most, history,
  bookmarks, find in page, settings, a black theme, 30 languages.
- Blink and V8 with its JIT, on an ARMv6 processor.
- Pages put together by the phone's graphics chip (OpenGL ES 2.0).
- A built-in ad and tracker blocker (EasyList and EasyPrivacy).
- Certificates checked with the Chrome Root Store.

## What it needs

- A phone with Symbian Belle (or Anna, not tried) that installs unsigned packages.
- About 105 MB free on the disk **C:**. Venetium is installed there and nowhere
  else: Symbian reads a program's code piece by piece from C: only, and from any
  other disk it would have to fit into the memory whole.

## License

[GPL-3.0](LICENSE). Chromium is under its own licenses.
