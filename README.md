# QuickShot

**English** | [简体中文](README.zh-CN.md)

A tiny, fast screenshot tool for Windows, written in plain Win32 C++. One ~420 KB executable, no runtime, no installer, about 2 MB of memory while idle.

- **Capture** – `Alt+A`, then hover to snap to a window/control or drag your own area
- **Annotate** – rectangle, ellipse, arrow, pen, text, mosaic; 6 colours, 3 sizes, undo
- **Copy / save / pin** – copy to clipboard, save as PNG/JPG, or pin the shot on top of all windows
- **Long screenshot** – scroll by hand and QuickShot stitches the pages, skipping fixed headers/footers
- **OCR & translation** – recognise text with the built-in Windows OCR, then translate it in place on the image (English ⇄ Chinese), or extract it as editable text
- **GIF recording** – `Alt+S`, pick an area, record at up to 25 fps with its own lossless-when-possible GIF encoder; the result goes straight to the clipboard
- **Settings window** – hotkeys, GIF options, save format, autostart

## Download

Grab `QuickShot.exe` from [Releases](../../releases) and run it. It lives in the system tray.
Windows 10 2004+ / Windows 11, x64.

> The exe is not code-signed, so SmartScreen may warn the first time. You can also build it yourself (see below).

## Usage

| Action | What it does |
|---|---|
| `Alt+A` | Start a screenshot |
| `Alt+S` | Record a GIF: select an area → click **● Start recording** (it appears where you released the mouse) → press the hotkey again or click **Stop**; `Esc` cancels |
| Hover + click | Select the window or control under the mouse |
| Drag | Select an area; drag edges/corners to resize, drag inside to move; arrow keys move, `Shift`+arrows resize |
| `Enter` / double-click / `Ctrl+C` | Copy to clipboard |
| `Ctrl+S` | Save as PNG or JPG |
| Right-click | Clear the selection, or exit if there is none |
| `Esc` | Exit |
| Extract text | OCR the selection into an editable window, translate on demand |
| Translate | Replace the text on the image with its translation (click again to restore); copy/pin then use the translated image |
| Pin | Keep the shot on top: drag to move, wheel to zoom, double-click or `Esc` to close |
| Long screenshot | Click **Long**, then scroll slowly inside the green frame; click **Done** to copy |

Tray icon: left-click to capture; right-click for GIF recording, **Settings…**, autostart and exit.
Settings are stored in `QuickShot.ini` next to the exe (delete it to reset). `QuickShot.exe --settings` opens the settings window.

With several monitors, only the monitor under the mouse is captured (much faster on high-resolution setups); move the mouse to another monitor and the capture follows it.

## GIF recording

- Default 15 fps with the mouse cursor; the red frame and the control bar are never recorded. Stops automatically after 60 s (configurable) or 80 MB.
- Each frame stores only the region that changed; frames with ≤255 colours (text, UI) are encoded losslessly, identical frames cost nothing.
- WeChat sends GIFs larger than ~10 MB as files instead of stickers, so QuickShot also produces a down-scaled copy; when the original exceeds 8 MB the clipboard gets the smaller `…_微信.gif`, and **Save as…** still saves the original.
- Files go to a `GIF` folder next to the exe by default (configurable).

## Translation and privacy

- OCR uses the Windows built-in engine and runs **offline**. Install the OCR language packs you need (Settings → Time & language → Language).
- Translation is **online**: Microsoft Translator (the endpoint used by Edge's page translation, no key needed) → Google → MyMemory as fallbacks. Only the recognised text is sent to these services; nothing else leaves your machine.
- These are unofficial free endpoints and may change without notice.

## Building

Requires Visual Studio 2019/2022 or Build Tools with the **Desktop development with C++** workload.

```bat
build.cmd
```

The script finds the newest Visual Studio installation with `vswhere` (or uses `cl.exe` if it is already on PATH) and produces a statically linked `QuickShot.exe`.

Hidden test switches: `--ocr-test <image> <out.txt>`, `--long-test x y w h`, `--gif-test x y w h ms`, `--gif-enc-test <out.gif> <img1.png> …`.

## Notes on performance

- Capturing uses GDI `BitBlt` (~50 ms for one 1440p/4K screen on a normal CPU). DXGI desktop duplication was tried, but it is only faster with a resident D3D device, which costs tens of MB of memory.
- Most of the capture time is copying pixels from the GPU, so it scales with screen resolution and CPU/memory clock.

## License

[GPL-3.0-or-later](LICENSE) © 2026 apaidcover26-sketch
