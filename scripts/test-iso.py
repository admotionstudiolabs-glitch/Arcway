#!/usr/bin/env python3
"""Boot the supplied Live ISO and install to a newly created, local VM disk."""

import argparse
import gzip
import json
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import time


def qmp_request(connection, command, arguments=None):
    request = {"execute": command, "arguments": arguments or {}}
    connection.write((json.dumps(request) + "\n").encode())
    connection.flush()
    for line in connection:
        message = json.loads(line)
        if "error" in message:
            raise RuntimeError(message["error"])
        if "return" in message:
            return message["return"]
    raise RuntimeError("QEMU closed the monitor")


def press_key(connection, key):
    qmp_request(connection, "send-key", {"keys": [{"type": "qcode", "data": key}], "hold-time": 40})
    time.sleep(0.09)


def log_in(connection):
    for char in "arcway-test\tdisposable-vm-only\n":
        press_key(connection, {"-": "minus", "\t": "tab", "\n": "ret"}.get(char, char))


def connect_vm_socket(client, endpoint, process, deadline):
    while process.poll() is None and time.monotonic() < deadline:
        try:
            client.connect(str(endpoint))
        except (FileNotFoundError, ConnectionRefusedError):
            time.sleep(0.25)
        else:
            return
    raise RuntimeError(f"QEMU did not open {endpoint.name}")


def wait_for_installer(process, serial, output, deadline):
    with socket.socket(socket.AF_UNIX) as client, (output / "serial.log").open("wb", buffering=0) as log:
        client.settimeout(2)
        connect_vm_socket(client, serial, process, deadline)
        prompt = b""
        repeats = 0
        while time.monotonic() < deadline and process.poll() is None:
            try:
                data = client.recv(65536)
            except TimeoutError:
                continue
            if not data:
                break
            log.write(data)
            prompt = (prompt + data)[-8192:].lower()
            if b"installation complete" in prompt or b"default=15>" in prompt:
                if repeats >= 4:
                    raise RuntimeError(f"Installer repeatedly returned to its final prompt. Check {output}")
                client.sendall(b"\r")
                prompt = b""
                repeats += 1
    if process.wait(timeout=max(1, deadline - time.monotonic())) != 0:
        raise RuntimeError(f"Installer VM failed. Check {output}")


def wait_for_dashboard(process, monitor, output, deadline, stage):
    screen = output / "screen.ppm"
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(15)
        connect_vm_socket(client, monitor, process, deadline)
        with client.makefile("rwb") as connection:
            connection.readline()
            qmp_request(connection, "qmp_capabilities")
            boot_selected = False
            login_submitted = False
            while time.monotonic() < deadline and process.poll() is None:
                qmp_request(connection, "screendump", {"filename": str(screen)})
                result = subprocess.check_output(["tesseract", screen, "stdout", "--psm", "11"],
                    text=True, stderr=subprocess.DEVNULL, timeout=15).casefold()
                (output / "screen.txt").write_text(result)
                if "arcway" in result and "game library" in result:
                    return
                menu_visible = "start installer" in result and any(label in result for label in
                    ("boot menu", "debian gnu/linux", "press enter to boot", "enter: boot", "live system"))
                if stage == "live" and not boot_selected and menu_visible:
                    press_key(connection, "ret")
                    boot_selected = True
                if stage == "installed" and not login_submitted and "enter your password" in result:
                    log_in(connection)
                    login_submitted = True
                time.sleep(5)
    raise RuntimeError(f"Arcway dashboard did not appear. Check {output}")


def run_vm(output, timeout, devices, *, stage):
    output.mkdir(parents=True, exist_ok=True)
    accel = "kvm:tcg" if Path("/dev/kvm").exists() else "tcg"
    with tempfile.TemporaryDirectory(prefix="arcway-qmp-", dir="/tmp") as socket_dir:
        monitor = Path(socket_dir) / "qmp"
        serial = Path(socket_dir) / "serial"
        serial_device = f"unix:{serial},server=on,wait=off" if stage == "install" else f"file:{output / 'serial.log'}"
        command = ["qemu-system-x86_64", "-M", f"q35,smm=on,accel={accel}", "-m", "2048", "-smp", "2",
            "-display", "none", "-nic", "none", "-no-reboot",
            "-qmp", f"unix:{monitor},server=on,wait=off", "-serial", serial_device, *devices]
        with (output / "qemu.log").open("w") as log, subprocess.Popen(command, stderr=log, stdout=log) as process:
            try:
                deadline = time.monotonic() + timeout
                if stage == "install":
                    wait_for_installer(process, serial, output, deadline)
                else:
                    wait_for_dashboard(process, monitor, output, deadline, stage)
            finally:
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=10)
                    except subprocess.TimeoutExpired:
                        process.kill()
    print(f"PASS {output.name}", flush=True)


def install_and_reboot(iso, output, timeout):
    preseed = Path(__file__).resolve().parents[1] / "tests/iso-install.cfg"
    with tempfile.TemporaryDirectory(prefix="arcway-install-") as scratch:
        work = Path(scratch)
        installer = work / "install"
        subprocess.run(["xorriso", "-osirrox", "on", "-indev", iso,
            "-extract", "/install", installer], check=True)
        kernel = installer / "vmlinuz"
        graphical = installer / "gtk/initrd.gz"
        if (installer / "gtk/vmlinuz").is_file():
            kernel = installer / "gtk/vmlinuz"
        if not graphical.is_file():
            raise RuntimeError("The graphical Debian installer is missing from the ISO")
        shutil.copyfile(preseed, work / "preseed.cfg")
        overlay = subprocess.check_output(["cpio", "-o", "-H", "newc", "--quiet"],
            cwd=work, input=b"preseed.cfg\n")
        initrd = work / "initrd.gz"
        shutil.copyfile(graphical, initrd)
        with initrd.open("ab") as target:
            target.write(gzip.compress(overlay))

        disk = work / "test.qcow2"
        subprocess.run(["qemu-img", "create", "-f", "qcow2", disk, "12G"], check=True)
        storage = ["-drive", f"file={disk},if=virtio,format=qcow2"]
        options = ["-kernel", str(kernel), "-initrd", str(initrd), "-cdrom", str(iso),
            "-append", "auto=true priority=critical DEBIAN_FRONTEND=text console=ttyS0,115200n8"]
        run_vm(output / "install", timeout, storage + options, stage="install")
        run_vm(output / "installed-reboot", timeout, storage, stage="installed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ovmf", default=Path("/usr/share/OVMF"), type=Path)
    parser.add_argument("--timeout", default=900, type=int)
    parser.add_argument("--only", choices=("bios", "uefi", "install"))
    args = parser.parse_args()
    iso = args.iso.resolve(strict=True)
    output = args.output.resolve()
    usb = ["-drive", f"if=none,id=live,file={iso},format=raw,readonly=on", "-device", "qemu-xhci",
        "-device", "usb-storage,drive=live,bootindex=1"]
    if args.only in (None, "bios"):
        run_vm(output / "bios-usb", args.timeout, usb, stage="live")
    if args.only in (None, "uefi"):
        with tempfile.TemporaryDirectory(prefix="arcway-uefi-") as scratch:
            variables = Path(scratch) / "vars.fd"
            shutil.copyfile(args.ovmf / "OVMF_VARS_4M.ms.fd", variables)
            firmware = ["-global", "driver=cfi.pflash01,property=secure,value=on",
                "-drive", f"if=pflash,format=raw,readonly=on,file={args.ovmf / 'OVMF_CODE_4M.ms.fd'}",
                "-drive", f"if=pflash,format=raw,file={variables}"]
            run_vm(output / "uefi-usb", args.timeout, firmware + usb, stage="live")
            if "UEFI Secure Boot is enabled" not in (output / "uefi-usb/serial.log").read_text():
                raise RuntimeError("The guest did not confirm that Secure Boot was enabled")
    if args.only in (None, "install"):
        install_and_reboot(iso, output, args.timeout)


if __name__ == "__main__":
    main()
