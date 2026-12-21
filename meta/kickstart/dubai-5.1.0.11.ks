# DisplayName: Jolla dubai/aarch64 (release) 1
# KickstartType: release
# DeviceModel: dubai
# DeviceVariant: motorola-dubai
# Brand: Jolla
# SuggestedImageType: fs
# SuggestedArchitecture: armv7hl

timezone --utc UTC

### Commands from /tmp/sandbox/usr/share/ssu/kickstart/part/dubai
part / --fstype="ext4" --size=3000 --label=root
part /home --fstype="ext4" --size=800 --label=home

## No suitable configuration found in /tmp/sandbox/usr/share/ssu/kickstart/bootloader

repo --name=adaptation-common-dubai-5.1.0.11 --baseurl=https://releases.jolla.com/releases/5.1.0.11/jolla-hw/adaptation-common/aarch64/
repo --name=adaptation-community-dubai-5.1.0.11 --baseurl=file:///home/nichroot/sail-to-dubai/rpms/
repo --name=adaptation-community-common-dubai-5.1.0.11 --baseurl=https://repo.sailfishos.org/obs/nemo:/devel:/hw:/common/sailfish_latest_aarch64/
repo --name=apps-5.1.0.11 --baseurl=https://releases.jolla.com/jolla-apps/5.1.0.11/aarch64/
repo --name=customer-jolla-5.1.0.11 --baseurl=https://releases.jolla.com/features/5.1.0.11/customers/jolla/aarch64/
repo --name=hotfixes-5.1.0.11 --baseurl=https://releases.jolla.com/releases/5.1.0.11/hotfixes/aarch64/
repo --name=jolla-5.1.0.11 --baseurl=https://releases.jolla.com/releases/5.1.0.11/jolla/aarch64/

%packages
patterns-sailfish-device-configuration-dubai
%end

%attachment
### Commands from /tmp/sandbox/usr/share/ssu/kickstart/attachment/dubai
/boot/hybris-boot.img

%end

%pre --erroronfail
export SSU_RELEASE_TYPE=release
### begin 01_init
touch $INSTALL_ROOT/.bootstrap
### end 01_init
%end

%post --erroronfail
export SSU_RELEASE_TYPE=release
### begin 01_arch-hack
if [ "aarch64" == armv7hl ] || [ "aarch64" == armv7tnhl ] || [ "aarch64" == aarch64 ]; then
    # Without this line the rpm does not get the architecture right.
    echo -n "aarch64-meego-linux" > /etc/rpm/platform

    # Also libzypp has problems in autodetecting the architecture so we force tha as well.
    # https://bugs.meego.com/show_bug.cgi?id=11484
    echo "arch = aarch64" >> /etc/zypp/zypp.conf
fi
### end 01_arch-hack
### begin 01_rpm-rebuilddb
# Rebuild db using target's rpm
echo -n "Rebuilding db using target rpm.."
rm -f /var/lib/rpm/__db*
rpm --rebuilddb
echo "done"
### end 01_rpm-rebuilddb
### begin 50_oneshot
# exit boostrap mode
rm -f /.bootstrap

# export some important variables until there's a better solution
export LANG=en_US.UTF-8
export LC_COLLATE=en_US.UTF-8

# run the oneshot triggers for root and first user uid
UID_MIN=$(grep "^UID_MIN" /etc/login.defs |  tr -s " " | cut -d " " -f2)
DEVICEUSER=`getent passwd $UID_MIN | sed 's/:.*//'`

if [ -x /usr/bin/oneshot ]; then
   /usr/bin/oneshot --mic
   su -c "/usr/bin/oneshot --mic" $DEVICEUSER
fi
### end 50_oneshot
### begin 60_ssu
if [ "$SSU_RELEASE_TYPE" = "rnd" ]; then
    [ -n "5.1.0.11" ] && ssu release -r 5.1.0.11
    [ -n "@FLAVOUR@" ] && ssu flavour @FLAVOUR@
    ssu mode 2
else
    [ -n "5.1.0.11" ] && ssu release 5.1.0.11
    ssu mode 4
fi
### end 60_ssu
### begin 90_accept_unsigned_packages
sed -i /etc/zypp/zypp.conf \
    -e '/^# pkg_gpgcheck =/ c \
# Modified by kickstart. See sdk-configs sources\
pkg_gpgcheck = off
'
### end 90_accept_unsigned_packages
### begin 90_zypper_skip_check_access_deleted
[ -f /etc/zypp/zypper.conf ] && sed -i /etc/zypp/zypper.conf \
    -e '/^# *psCheckAccessDeleted =/ c \
# Modified by kickstart. See sdk-configs sources\
psCheckAccessDeleted = no
'
### end 90_zypper_skip_check_access_deleted
true
%end

%post --nochroot --erroronfail
export SSU_RELEASE_TYPE=release
### begin 50_os-release
(
CUSTOMERS=$(find $INSTALL_ROOT/usr/share/ssu/features.d -name 'customer-*.ini' \
    |xargs --no-run-if-empty sed -n 's/^name[[:space:]]*=[[:space:]]*//p')

cat $INSTALL_ROOT/etc/os-release
echo "SAILFISH_CUSTOMER=\"${CUSTOMERS//$'\n'/ }\""
) > $IMG_OUT_DIR/os-release
### end 50_os-release
### begin 99_check_shadow
IS_BAD=0

echo "Checking that no user has password set in /etc/shadow."
# This grep prints users that have password set, normally nothing
if grep -vE '^[^:]+:[*!]{1,2}:' $INSTALL_ROOT/etc/shadow
then
    echo "A USER HAS PASSWORD SET! THE IMAGE IS NOT SAFE!"
    IS_BAD=1
fi

# Checking that all users use shadow in passwd,
# if they weren't the check above would be useless
if grep -vE '^[^:]+:x:' $INSTALL_ROOT/etc/passwd
then
    echo "BAD PASSWORD IN /etc/passwd! THE IMAGE IS NOT SAFE!"
    IS_BAD=1
fi

# Fail image build if checks fail
[ $IS_BAD -eq 0 ] && echo "No passwords set, good." || exit 1
### end 99_check_shadow
%end

