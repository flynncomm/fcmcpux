"""Run one prebuilt S3 image in internal RAM through the ROM downloader."""
import argparse
from pathlib import Path
import sys
import time

import esptool
import serial


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="explicit USB Serial/JTAG port in BOOT mode")
    parser.add_argument("--panel", action="store_true",
                        help="drive the Waveshare ESP32-S3-Touch-AMOLED-1.8 pins")
    args = parser.parse_args()
    name = "panel" if args.panel else "probe"
    image = Path(__file__).resolve().parent / "build" / (name + ".bin")
    if not image.is_file():
        sys.exit(f"Build first: make -C examples/display/s3 {name}")

    # Keep the same port open through the ROM-to-application handoff.
    link = serial.Serial(baudrate=115200, exclusive=True)
    link.dtr = link.rts = False
    link.port = args.port
    with link:
        chip = esptool.detect_chip(link, connect_mode="no-reset", connect_attempts=3)
        if chip.CHIP_NAME != "ESP32-S3" or chip.IS_STUB or chip.secure_download_mode:
            sys.exit("Requires an ESP32-S3 in normal ROM download mode.")
        if chip.uses_usb_otg():
            sys.exit("Use USB Serial/JTAG or UART0 for the diagnostic console.")
        esptool.load_ram(chip, str(image))
        link.timeout = 0.5
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            line = link.read_until(b"\n", 128)
            _, prefix, status = line.partition(b"FCMCPUx S3 ")
            if not prefix or not line.endswith(b"\n"):
                continue
            print((prefix + status).decode("ascii", errors="replace").strip())
            if not status.startswith(b"SENT:" if args.panel else b"PASS:"):
                sys.exit(1)
            return
    sys.exit("No S3 result. Check the USB port and re-enter BOOT mode.")


if __name__ == "__main__":
    try:
        main()
    except (esptool.FatalError, serial.SerialException) as error:
        sys.exit(str(error))
