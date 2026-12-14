# oddor-gear-dkms

Linux driver for the ZSC ODDOR-GEAR USB shifter (`478a:7353`).

## Supported devices

Only `478a:7353` (ZSC ODDOR-GEAR). It won't touch anything else. If you've got a different shifter with a different VID:PID, open an issue and I'll look at adding it.

Raw USB report is 49 bytes:
```
- byte 0     - u8 bitmask (0-128)
               [0 - neutral, 1 - 1st, 2 - 2nd, 4 - 3rd, 8 - 4th, 16 - 5th, 32 - 6th, 64 - 7th, 128 - reverse/8th]
- byte 1-48  - static (a sequence of 0 and 255) unused values? They don't change when the lever is moved.
```

This driver exposes:
- `BTN_TRIGGER` - first gear
- `BTN_THUMB`   - second gear
- `BTN_THUMB2`  - third gear
- `BTN_TOP`     - fourth gear
- `BTN_TOP2`    - fifth gear
- `BTN_PINKIE`  - sixth gear
- `BTN_BASE`    - seventh gear
- `BTN_BASE2`   - reverse gear

## Requirements

DKMS, kernel headers, gcc/make. On Arch:

```bash
sudo pacman -S --needed linux-headers dkms base-devel
```

Debian/Ubuntu:
```bash
sudo apt install linux-headers-$(uname -r) dkms build-essential
```

Fedora:
```bash
sudo dnf install kernel-devel dkms make gcc
```

## Install

```bash
git clone <this-repo-url>
cd oddor-gear-dkms
sudo mkdir -p /usr/src/oddor-gear-1.0
sudo cp kernel-module/{Makefile,dkms.conf,oddor_gear.c} /usr/src/oddor-gear-1.0/
sudo dkms add oddor-gear/1.0
sudo dkms install oddor-gear/1.0
```

After that just unplug/replug the shifter (or reboot). It'll load on its own from then on and DKMS will rebuild it whenever the kernel updates, same as any other DKMS module.

## Uninstall

```bash
sudo dkms remove oddor-gear/1.0 --all
sudo rm -rf /usr/src/oddor-gear-1.0
```

## Acknowledgement

Most of the code is borrowed from this solution (GPL-2.0) -
[Voten641/oddor-handbrake-linux](https://github.com/Voten641/oddor-handbrake-linux/blob/main/kernel-module/oddor_handbrake.c)

Thank you very much, Voten641!


## License

GPL-2.0-only, see [LICENSE](LICENSE).

