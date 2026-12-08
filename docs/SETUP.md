# Environment setup: QNX 8.0 + QEMU

Path used for this project: **Windows 11 host → WSL2 (Ubuntu) → QNX SDP 8.0 →
QSTI for QEMU**. It is the shortest documented route when you do not have a
native Linux machine or a Raspberry Pi.

Every command below is run **inside WSL2**, except where marked *Windows*.

## 1. WSL2 + Ubuntu (one time, needs administrator)

*Windows, PowerShell as administrator:*

```powershell
wsl --install -d Ubuntu-22.04
```

Reboot if asked, create your Linux user, then verify:

```sh
wsl -l -v            # VERSION must be 2
```

If WSL2 was already there but the distribution is 24.04, that is also
supported by the QNX 8.0 release notes; 22.04 is simply the most conservative
choice.

Optional, for KVM acceleration (much better timing numbers):

```ini
# C:\Users\<you>\.wslconfig
[wsl2]
nestedVirtualization=true
memory=8GB
```

then `wsl --shutdown` and verify `/dev/kvm` exists inside WSL.

## 2. myQNX account and the free license

1. Create a myQNX account at <https://qnx.com/account/login.html>.
2. Request the **QNX Everywhere** non-commercial license:
   <https://qnx.com/products/everywhere/>.
3. Watch your inbox — **this request is processed manually**. This is the only
   step you cannot rush, so do it before anything else in this document.

## 3. QNX Software Center and SDP 8.0

Inside WSL2, download the Linux QNX Software Center from the myQNX portal
(Downloads → QNX Software Center), then:

```sh
chmod +x qnx-software-center-*.run
./qnx-software-center-*.run          # graphical installer; QNX's WSL2 guide
                                     # also documents the CLI options
```

Install, sign in, then install the packages:

- `com.qnx.qnx800` — **QNX Software Development Platform 8.0**
- `com.qnx.qnx800.quickstart.qemu` — **Quick Start Target Image for QEMU**
  (under *Reference Images*; untick "Show Only Latest Version" if it is hidden)

The image lands in `~/qnx800/images/qemu`, and the SDP environment script is
`~/qnx800/qnxsdp-env.sh`.

```sh
. ~/qnx800/qnxsdp-env.sh
qcc -V                              # lists available targets
```

## 4. QEMU

```sh
sudo apt update
sudo apt install -y qemu-system-x86 qemu-utils libvirt-clients \
                    libvirt-daemon-system bridge-utils net-tools
```

## 5. Unpack and boot the target (once)

```sh
cd ~/qnx800/images/qemu
./unpack_qemu_image.sh
```

From this repository:

```sh
./scripts/run-qemu.sh               # interactive console, Ctrl-A X to quit
./scripts/run-qemu.sh --serial      # headless, serial.log + port forwards
```

With the interactive console, wait for `Startup complete`; you get a shell
without a login. To find the target address: `mkqnximage --getip` from the
image directory.

Default credentials of the QSTI: **`qnxuser` / `qnxuser`**.

## 6. Build and deploy

```sh
./scripts/build.sh                  # x86_64 for QEMU
ARCH=aarch64le ./scripts/build.sh   # Raspberry Pi 5
./scripts/deploy.sh qnxuser@10.0.2.15
```

Then on the target:

```sh
/tmp/rtscope -r 1000 -P 63 &
/tmp/rtscope-ctl status
```

## 7. Dashboard

```sh
./scripts/demo.sh 10.0.2.15         # then open http://127.0.0.1:8090
./scripts/demo.sh --log serial.log  # read-only, from a serial capture
```

Note: the browser runs on Windows. `127.0.0.1:8090` from Windows reaches WSL2
through the localhost forwarding WSL2 sets up. If it does not, run
`hostname -I` inside WSL and open `http://<wsl-ip>:8090` — the bridge already
binds to `127.0.0.1` only, so forward the port instead if you prefer:
`ssh -L 8090:127.0.0.1:8090` from Windows to WSL, or change the bind address in
`dashboard/bridge.py`.

## Documented vs. verified

Stated plainly, because it matters when something does not work:

| Step | Status |
|---|---|
| QNX SDP 8.0 supported on Ubuntu 22.04/24.04 hosts | documented by QNX |
| QSTI for QEMU usable on Ubuntu 22.04/24.04 | documented by QNX |
| QNX documents a WSL2 workflow | documented (QNX devblog, "Using QNX with WSL2") |
| QSTI + QEMU + KVM **inside WSL2** | **not documented by QNX** — works on many machines, be ready to fall back to TCG |
| Guest network with `-nic user` | **not documented for the QSTI** — if the guest does not get `10.0.2.15`, use the serial console and `-j` telemetry |

Fallbacks, in order, if the network does not come up:

1. `./scripts/run-qemu.sh` (interactive console) + `/tmp/rtscope -j` +
   `./scripts/demo.sh --log serial.log`.
2. Raspberry Pi 5 QSTI (`com.qnx.qnx800.quickstart.rpi5`) — real hardware, real
   numbers, no virtualization layer at all.
