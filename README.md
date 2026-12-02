# Arcway

Arcway is a Debian 13 desktop and live-image build for a 64-bit Acer Aspire F5. It uses a native SDL launcher on Openbox. The home screen has six tiles for installed Linux games, files, Arcway Web, settings, a terminal and power controls. The interface uses original artwork and takes its cues from console dashboards.

![Arcway home screen](assets/home-preview.png)

## Build the bootable USB image

Use an x86-64 Debian 13 machine or VM with internet access and at least 15 GB free for the build. Run these commands from the project directory.

```sh
sudo apt update
sudo apt install apt-utils ca-certificates debootstrap debian-archive-keyring file \
  live-build rsync wget xz-utils \
  xorriso squashfs-tools dosfstools mtools g++ make pkg-config \
  libsdl2-dev libx11-dev libxtst-dev libwebkit2gtk-4.1-dev python3-pil fonts-dejavu-core fonts-dejavu-mono
sudo ./scripts/build-iso.sh
```

The build prints a new directory under `build/releases/` containing `arcway-amd64.iso`, its verified SHA-256 checksum, and the SHA-256 fingerprint of the build inputs. To verify a downloaded image, open its directory and run `sha256sum -c arcway-amd64.iso.sha256`. The build requires signed UEFI boot files and checks that the image contains both BIOS and UEFI boot entries. GitHub's **Build Arcway ISO** workflow uploads the image, tests USB boot with BIOS and Secure Boot, and exercises the installer and reboot using a temporary VM disk. Check the workflow result for the image you download.

1. Write the ISO to a USB drive as a disk image. This erases the selected USB drive.
2. Start the Acer and tap **F12** at the Acer logo. Select the USB drive. On models with the F12 option disabled, enter firmware setup with **F2** and enable **F12 Boot Menu**. [Acer boot-menu instructions](https://community.acer.com/en/en/kb/articles/563-why-cant-i-get-the-f12-boot-menu-to-work-on-my-notebook-or-netbook)
3. Choose the live entry first. Check the display, touchpad, audio, Wi-Fi, suspend and controller on the laptop. Live-session changes are temporary.
4. To install to disk, back up your files and reboot and choose the graphical Debian installer. Review the target disk and partition choices before committing changes. After installation, sign in to the **Arcway** session. [Debian Live installer documentation](https://live-team.pages.debian.net/live-manual/html/live-manual/customizing-installer.en.html)

The package list includes firmware for several Intel, Atheros, Broadcom, NVIDIA and Realtek devices. Aspire F5 model variants have different hardware. Use wired Ethernet if your adapter needs extra firmware during first boot.

### Use an existing Debian 13 installation

Run `sudo ./scripts/install-session.sh` from the project directory on x86-64 Debian 13, then sign out and select **Arcway** in the login screen's session menu. The installer adds the session and its Debian package dependencies. It leaves disk partitions in place.

If the existing Debian account cannot adjust panel brightness, check its membership in the `video` group and sign in again after changing it. The Wi-Fi settings show interfaces managed by NetworkManager. Existing interfaces configured through `/etc/network/interfaces` can remain under ifupdown control.

## Controls

| Action | Keyboard | Mouse / touchpad | Controller |
| --- | --- | --- | --- |
| Move selection | Arrow keys or WASD | Point at a tile or row | D-pad or left stick |
| Open or select | Enter or Space | Left click | Bottom face button, Cross on DualShock |
| Back | Esc or Backspace | Back button or right click | Right face button, Circle on DualShock |
| Return to launcher | Super + Space in the Arcway session | Close the foreground application | Hold View / Share in the Linux session |

Plug in a DualShock 4, Xbox controller, or another SDL-mapped gamepad over USB to start. For wireless use, open **Settings → Bluetooth** with the keyboard or mouse and pair the controller. A connected, mapped controller changes the header to **Gamepad On** and keeps the controller prompts visible. Hold the controller's View / Share button for about a second to bring the dashboard to the front from another app in the Linux session. Controller mouse mode lets you point and click in desktop apps.

The library discovers installed apps whose Linux desktop entries have the `Game` category. Install games through your usual Debian tools or copy game shortcuts into `~/.local/share/applications`. Arcway launches the desktop entry through GIO. Volume and brightness use the minus and plus controls or the left and right inputs.

### Controller mouse

Keep the Arcway dashboard running and tap **View** on Xbox, **Share** on DualShock 4, or **Create** on DualSense to switch the desktop mouse on or off. The controls also work while another app is in front.

| Mouse action | Controller |
| --- | --- |
| Move the cursor | Swipe the touchpad or move the right stick. |
| Left-click or drag | **Cross / A**, **L3**, or **RT / R2**. Hold while moving to drag. |
| Right-click | Press the touchpad, **R3**, or **LT / L2**. |
| Scroll | Hold **R1 / RB** and tilt the right stick up or down. |
| Escape or Tab (Linux) | **Circle / B** for Escape, **Square / X** for Tab. |

On the Acer, the mouse uses Arcway's X11 session. In the Mac preview, the first use may prompt for Accessibility access. Allow **Arcway** under **System Settings → Privacy & Security → Accessibility**, then tap the controller button again.

## Browse from Arcway

Open **Web**, then enter a game's address or a search. Use **Dashboard** to close the browser and return to the home screen. Press Command + L on macOS or Ctrl + L on Debian to focus the address bar. Games handle keyboard, mouse, and gamepad input through the browser engine.

### Browser controller controls

- With a controller connected, the browser opens with **Address** selected. Move with the D-pad or left stick, select with the bottom face button (**A / Cross**), and back out with the right face button (**B / Circle**).
- Select **Address** or press **Y / Triangle** in browser controls for the on-screen keyboard. It has Shift, symbols, space, Delete, Clear and Go. **X / Square** deletes. The physical keyboard shortcut is **Command + K** on macOS or **Ctrl + K** on Debian.
- After **Go**, the controller can browse the page. Use up and down to focus links or buttons, left and right to scroll, and **A / Cross** to activate. Some embedded frames and games use their own controls.
- Choose **Play / browse** to give the page focus for playing. On Linux in controller mode, tap **Menu / Options** for **Esc**. Hold it to bring back browser controls. In the Mac preview, a tap enters play mode.
- Choose **Dashboard** to return to Arcway. On Linux, holding **View / Share** brings Arcway forward. Opening **Web** again brings an open browser back to the front.

Arcway Web uses system WebKit on macOS and WebKitGTK on Debian. The dashboard starts the browser on demand and closes its window when you return. Browser games that require a different engine may behave differently.

On Debian, choosing an editable field on a page opens the on-screen keyboard. Move through the form with the controller or point at a field in mouse mode. **Done** closes the keyboard and returns to the page. Use the page's own controls to submit the form.

On Debian, open **Games** in the browser toolbar or **Install games** in the controller panel. Choose a title from the Debian catalog and select **Install**. If prompted, authenticate as a system administrator. Arcway opens the desktop keyboard when it detects a controller. Tap **Share / View** if you need the pointer to use it. To add a browser game, open its page and choose **Save web game**. Saved pages open in Arcway Web under your account. Return to the dashboard and open **Game Library** to launch either kind of game. OpenArena offers a local match against bots and sets up the joystick bindings on first launch if you have no existing player configuration.

## Build and test the launcher

On Debian, use the compiler and SDL/font dependencies in the build block above. On macOS, an SDL2 development package, Python with Pillow and the three DejaVu faces used by `scripts/make-font.py` are needed. Set `FONT_DIR` to the directory containing those fonts if they are outside the default Debian location.

```sh
make test
ARCWAY_ASSETS=build/assets ./build/arcway --windowed
```

The smoke tests run without a display. They check launcher input, virtual gamepad navigation, controller mouse movement and button transitions, the browser Menu hold, and on-screen keyboard selection. Run `make mac-preview` on macOS to package the dashboard and its embedded WebKit browser as `build/Arcway.app`. The boot image and physical laptop hardware require separate verification.
