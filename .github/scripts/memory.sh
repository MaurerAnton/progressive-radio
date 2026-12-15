# SPDX-License-Identifier: AGPL-3.0-only
#!/usr/bin/env bash
# Memory for template-heavy compilation, as every heavy CI job sets it up:
# unused SDKs on the runner removed for room, then compressed swap in memory
# (zram) used first, and a swap file on the disk after it (32 GiB, or
# PRADIO_SWAP_GB).
set -euo pipefail
sudo rm -rf /usr/local/lib/android /usr/share/dotnet /opt/ghc /usr/local/.ghcup
sudo swapoff -a || true
sudo rm -f /mnt/pradio.swap

zram() {
  sudo modprobe zram 2>/dev/null ||
    { sudo apt-get install -y "linux-modules-extra-$(uname -r)" >/dev/null && sudo modprobe zram; } || return 1
  local memory device
  memory=$(awk '/^MemTotal:/ { print $2 }' /proc/meminfo)
  device=$(sudo zramctl --find --size "${memory}KiB" --algorithm zstd) || return 1
  sudo mkswap "$device" >/dev/null
  # Taken before the file: the higher priority is used first.
  sudo swapon --priority 100 "$device"
  # Swapping to memory is cheap: swapped to rather than dropping the page
  # cache, and a page at a time (no read-ahead, which only pays on a disk).
  sudo sysctl -q -w vm.swappiness=180 vm.page-cluster=0
}
zram || echo "zram unavailable here: swap on the disk only"

# 32 GiB by default; a job that needs more says so through PRADIO_SWAP_GB.
sudo fallocate -l "${PRADIO_SWAP_GB:-32}G" /mnt/pradio.swap
sudo chmod 600 /mnt/pradio.swap
sudo mkswap /mnt/pradio.swap >/dev/null
sudo swapon --priority 10 /mnt/pradio.swap
swapon --show
free -h
df -h / /mnt
