set -eu
mkdir -p /lib/firmware
tar xf /radio.tar -C /lib/firmware
p=/sys/bus/pci/devices/0000:01:00.0
[[ -f $p/vendor && $(cat $p/vendor) == 0x168c && $(cat $p/device) == 0x003e ]] || exit 41
if [[ -e $p/driver && ! -d /sys/class/net/wlan0 ]];then
 [[ $(basename "$(readlink -f "$p/driver")") == ath10k_pci ]] || exit 42
 echo 0000:01:00.0 > /sys/bus/pci/drivers/ath10k_pci/unbind
fi
if [[ ! -e $p/driver ]];then echo 0000:01:00.0 > /sys/bus/pci/drivers/ath10k_pci/bind;fi
for i in {1..18};do test ! -d /sys/class/net/wlan0 || break;sleep 1;done
dmesg|grep -i ath10k|tail -18||true
test -d /sys/class/net/wlan0 || exit 43
echo WIFI_READY
