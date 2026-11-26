################################################################################
#
# disc-linux
#
################################################################################

DISC_LINUX_VERSION = 7.4-rc4
DISC_LINUX_SOURCE = linux-$(DISC_LINUX_VERSION).tar.gz
DISC_LINUX_SITE = https://git.kernel.org/torvalds/t
DISC_LINUX_LICENSE = GPL-2.0
DISC_LINUX_LICENSE_FILES = COPYING
DISC_LINUX_DEPENDENCIES = busybox disc-radio-firmware disc-stock-blobs discjump host-bison host-flex host-libopenssl
DISC_LINUX_BOARD = $(BR2_EXTERNAL_DISC_PATH)/board/disc
DISC_LINUX_TARGET = $(TARGET_DIR)/usr/lib/discfw/kernel

# git.kernel.org compresses its snapshots on the fly: check the tar stream (= git archive of v7.4-rc4), not the .gz
DISC_LINUX_TAR_SHA256 = a0eb3d3805ba5b05868939dc64920ce9c131fa1ba4a72b517706ddd68d53997d

DISC_LINUX_KMAKE = $(HOST_MAKE_ENV) $(MAKE) -C $(@D) ARCH=mips CROSS_COMPILE=$(TARGET_CROSS) HOSTCC="$(HOSTCC) $(HOST_CFLAGS) $(HOST_LDFLAGS)"

define DISC_LINUX_EXTRACT_CMDS
	echo "$(DISC_LINUX_TAR_SHA256)  -" > $(@D)/.tar.sha256
	gzip -dc $(DISC_LINUX_DL_DIR)/$(DISC_LINUX_SOURCE) | sha256sum -c $(@D)/.tar.sha256
	gzip -dc $(DISC_LINUX_DL_DIR)/$(DISC_LINUX_SOURCE) | $(TAR) --strip-components=1 -C $(@D) $(TAR_OPTIONS) -
endef

define DISC_LINUX_BUILD_CMDS
	CROSS_COMPILE=$(TARGET_CROSS) $(DISC_LINUX_BOARD)/mkinitramfs.sh $(@D)/initramfs $(TARGET_DIR) > $(@D)/initramfs.list
	$(DISC_LINUX_KMAKE) snowsky_disc_defconfig
	$(@D)/scripts/config --file $(@D)/.config --set-str INITRAMFS_SOURCE $(@D)/initramfs.list
	$(DISC_LINUX_KMAKE) olddefconfig
	$(DISC_LINUX_KMAKE) -j$(PARALLEL_JOBS) vmlinux
	$(TARGET_OBJCOPY) -O binary -R .reginfo -R .notes -R .note -R .comment -R .mdebug -R .note.gnu.build-id -R .MIPS.abiflags $(@D)/vmlinux $(@D)/vmlinux.bin
	$(TARGET_READELF) -h $(@D)/vmlinux | sed -n 's/.*Entry point address: *//p' > $(@D)/entry
	$(TARGET_CROSS)strings $(@D)/vmlinux | grep -m1 '^Linux version ' > $(@D)/version
endef

define DISC_LINUX_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/vmlinux.bin $(DISC_LINUX_TARGET)/vmlinux.bin
	$(INSTALL) -D -m 0644 $(@D)/entry $(DISC_LINUX_TARGET)/entry
	$(INSTALL) -D -m 0644 $(@D)/version $(DISC_LINUX_TARGET)/version
endef

$(eval $(generic-package))
