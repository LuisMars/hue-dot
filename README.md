# Light Remote for Philips Hue

Control lights, rooms and zones from a [Kode Dot](https://docs.kode.diy/). The Dot finds your Bridge on the local network and talks to it directly over HTTPS. No IP address to type or cloud account to connect.

![Simulator screens showing the light list, brightness dial, colour wheel and white temperature slider](preview.png)

See four switches at once. Each light with a colour reading shows a sample and its colour name or white temperature. Tap a name to dim a light, change its colour or recall a scene. Save the lights and rooms you use most in **Favs**.

[Try the simulator](#try-the-simulator) · [Build and install](#build-and-install) · [Pair a bridge](#pair-a-bridge)

## Before you start

You need a Kode Dot running KodeOS and a Philips Hue Bridge with the local v2 API and at least one configured light. Put both devices on the same local network. Bluetooth-only lights need a Bridge to work with this app.

This independent app is provided by its developer, who is solely responsible for it. Signify does not provide or endorse it.

**Light sensitivity** — Some lighting effects can trigger migraines or seizures. Stop using the app immediately if you feel unwell.

## Pair a Bridge

1. Set up Wi-Fi and the clock in KodeOS. Open **Light Remote** and read the first-use notice.
2. Tap **Continue** to find nearby Bridges. If several appear, use the arrows to match the last six characters of the Bridge ID.
3. Press the physical link button on your Bridge and tap **Pair** on the Dot.

Your pairing survives restarts. If the saved IP stops working, the app looks for the same Bridge again and checks its certificate and ID before reusing the key.

## Everyday controls

A filled power switch means on. A coloured outline shows the last reported colour while off. Rooms and zones without a group colour use their lit bulbs, or their stored colours when the whole group is off. **Mixed** shows two representative colours. The same previews appear in **Favs** and on the dial. Tap **Refresh** to pick up changes made elsewhere.

| To | On the Dot |
|---|---|
| Switch a light or group | Tap its power button in the list or the centre of its dial. |
| Dim | Drag the ring or press up or down for 5% steps. Setting a level turns the light on. |
| Change colour | Tap **Colour** or the droplet. Drag around the wheel to select a hue and towards the centre to soften it. Tap **Apply**. |
| Adjust white light | Open the picker and select **White**. Drag from warm to cool or choose **Warm** (about 2700 K), **Neutral** (4000 K) or **Cool** (about 6500 K). Tap **Apply white**. |
| Recall a scene | Open a room or zone and tap **Scenes**. Tap a static scene to apply it or tap the play icon for a dynamic scene. |
| Save a favourite | Open the dial, tap the gear and choose **Add favourite**. Store up to 32 per Bridge. |
| Update readings | Tap **Refresh** below the list or in the gear menu. Switching tabs also refreshes. Changes from other controllers are not streamed. |
| Go back | Press the red button. In the list, press it again to cycle tabs. |

The picker shows the modes the Bridge reports for each light or group. A tunable white lamp opens directly in **White**. The slider and presets respect the reported temperature range. Screen colours are approximate. **Apply** turns the light on and sends your choice. Back discards the preview.

On the wheel, press left or right to change hue and up or down for saturation. On the white slider, left or down warms the light and right or up cools it. The blue button applies the selection.

**Trouble connecting?** Check that the Dot's clock is correct, the Bridge is reachable over IPv4 and your network allows multicast DNS. Guest Wi-Fi often isolates devices. Use **Scan again** to retry or the gear menu to change Bridges.

## Scenes

![Scene list, playback controls and speed adjustment on a simulated Bridge](scenes.png)

The list previews up to five colours from each scene. When a scene has no palette, the Dot looks for colour, white temperature and gradient settings on the individual lights.

- **Play** starts the dynamic palette. **Stop** returns to the saved still scene. This can change the colours and brightness.
- Tap a dynamic scene’s name to see its colours and speed. **Still** applies its fixed settings. The blue button toggles playback.
- Use **−** and **+** or the D-pad for five percentage point steps. **Save speed** or the blue button saves the setting on the Bridge for all controllers. **Cancel** or Back discards an unsaved change.
- Reopen **Scenes** to read changes from other controllers. Create scenes in the Hue app.

Playback controls appear for multicolour palettes and scenes the Bridge marks as playing or automatic. Individual bulbs may have limited support for dynamic playback. Speed controls require a speed reading.

## Privacy and unpairing

The Dot saves its Bridge key and favourites in unencrypted local storage. Treat your device and flash backups as sensitive. The app uses local discovery and the Bridge API. There is no analytics service.

To remove the saved key and all favourites from the Dot, choose **Forget Bridge** and confirm. This also works from the connection error screen. It does not revoke the key on the Bridge itself. Revoke that authorisation separately if the Dot is lost or the key may have been exposed.

## Try the simulator

The Linux simulator runs the firmware's LVGL interface with sample devices. It cannot reach your Bridge. Install a C/C++ toolchain, CMake, Ninja, Python 3 and Tk. Activate [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32p4/get-started/) 6.1.1 in your shell so it can fetch the pinned components.

```bash
git clone https://github.com/LuisMars/hue-dot.git
cd hue-dot
idf.py reconfigure
./simulator.sh
```

Use the arrow keys for the D-pad, Enter or Space for the blue button and Backspace for the red button. Click or drag to simulate touch. The simulator resets favourites when it closes.

```bash
./simulator.sh --setup   # First use and two simulated Bridges
./simulator.sh --test    # API and LVGL tests with snapshots in build-sim/
./simulator.sh --smoke   # Headless renderer and input checks
```

## Build and install

Run these commands from the repository root with ESP-IDF 6.1.1 active. The first build fetches [Kode SDK v0.1.5](https://github.com/kodediy/kode-sdk/tree/v0.1.5) and the components in [dependencies.lock](dependencies.lock).

```bash
idf.py build
cat build/flash_args
```

**Check the flash plan.** For this SDK, the only image must be `0x1a00000 hue_dot.bin`. Stop if any address or image differs. Leave KodeOS intact and never erase the flash.

Use a free serial port and replace `/dev/ttyACM0` with your own port below. The chip check restarts the Dot. Confirm that it reports an ESP32-P4 before installing.

```bash
python -m esptool --chip esp32p4 -p /dev/ttyACM0 --after hard-reset chip-id
```

Installing replaces the active test app. The project ID remains `hue_dot` for compatibility with earlier builds.

```bash
idf.py -p /dev/ttyACM0 flash
```

Hold Back and D-pad left for two seconds and release to return to KodeOS. For the optional launcher icon, use the [KodeOS app icon guide](https://docs.kode.diy/internals/app-icon) with project name `hue_dot` and the [appdata](appdata/) folder.

## Source and licence

- [UI](main/ui.c) uses LVGL and Kode's Outfit fonts. [Device entry point](main/app_main.c) connects it to the display and buttons.
- [Bridge transport](main/bridge.c) handles mDNS, HTTPS and local storage outside the UI task. [Hue requests](main/hue.c) map room and zone commands to their grouped light services.
- [Colour conversion](main/color.c) maps the wheel to CIE xy coordinates and clips to the lamp's colour gamut when available. White mode uses the Bridge's colour temperature command.
- [Simulator](sim/) and [tests](test/test.c) use fake data. Please remove device IDs, access keys and private room names from bug reports.

Released under [GPL-3.0-or-later](LICENSE). See [licence notices](NOTICE.md) for the template, dependencies and additional permissions.
