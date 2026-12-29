#!/bin/wingsh
# Users, sudo, su, passwd and the user tool, as dragon (the build's user, logged in at the start, with no
# password): run_tests.sh compares what it says (stdout and stderr) with accounts.expected. Passwords come
# from stdin (-S), from files: a line each (su's first, then the command's).
whoami
id
id -un
sudo -k
echo "" | sudo -S whoami
echo "" | sudo -S id
echo secret > pw.txt
echo secret >> pw.txt
sudo user add tester --full "Test User" -S < pw.txt
id tester
user info tester
sudo user info tester
sudo user groups tester +sudo
sudo user groups tester -sudo
sudo user groups tester +nope
echo wrong | su -S tester -c whoami
echo $?
echo secret | su -S tester -c "id -un"
echo secret > old.txt
echo secret >> old.txt
echo better >> old.txt
echo better >> old.txt
su -S tester -c "passwd -S" < old.txt
echo better | su -S tester -c whoami
echo $?
echo "" | sudo -S whoami
sudo user password dragon -S < pw.txt
sudo -k
echo wrong | sudo -S whoami
echo $?
echo secret | sudo -S whoami
user add nobody
user remove tester
arc -r snake
chown root pw.txt
passwd tester
sudo user remove tester --home
id tester
sudo user password dragon --none
sudo -k
echo "" | sudo -S -u dragon whoami
rm pw.txt old.txt
