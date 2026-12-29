#!/bin/wingsh
# flash, as dragon (sudo for the rest), on a machine that lets DragonOS flash its BIOS (the copy in the
# suite's folder): run_tests.sh compares what it says with flash.expected. Nothing stays staged: the
# suite's next starts don't flash.
flash --status
echo $?
flash /boot/firmware/bios.bin
echo $?
echo "" | sudo -S flash /boot/firmware/bios.bin --no-screen
echo $?
flash --status
ls -n /boot/firmware
echo "" | sudo -S flash /bin/ls
echo $?
ls -n /boot/firmware
echo "" | sudo -S flash --cancel
flash --status
flash --notice
