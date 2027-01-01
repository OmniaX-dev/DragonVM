#!/bin/wingsh
# man, as dragon: run_tests.sh compares what it says with man.expected. The pages are the build's, in
# /share/man (each package's man folder).
man -p whoami
echo $?
man -p whoami#examples
man -w ls
man -w less
man -w sudoers
man -k password
man -s files -l
man nothere
echo $?
man -p ls#nowhere
echo $?
man -s nosection ls
echo $?
man -p user user-autologin
# man -l lists every page there is (one a file), and the big ones, with their tables and code, open
var listed = len(split($(man -l)))
var installed = len(files("/share/man/*/*.man"))
if (listed == installed) { echo "every page is listed" } else { echo "$listed listed, $installed installed" }
for (name in ["wingsh", "wingsh-language", "disk", "arc"]) {
    var text = $(man -p $name)
    if (status != 0 || len(text) < 1000) { echo "$name: does not open" }
}
# A page's file, installed or not (a path, or a name ending in .man)
echo "name: mine" > /home/test/mine.man
echo "section: files" >> /home/test/mine.man
echo "summary: A page of my own" >> /home/test/mine.man
echo "---" >> /home/test/mine.man
echo "" >> /home/test/mine.man
echo "# Mine" >> /home/test/mine.man
echo "" >> /home/test/mine.man
echo "Only this." >> /home/test/mine.man
man -p mine.man
man -w ./mine.man
# open: what files are (/etc/filetypes), and what opens them; the user's types first
open -t mine.man /bin/ls /home/test /etc/passwd /home/test/shell.w
open -t nothere
echo $?
echo "type: man" > /home/dragon/config/filetypes
echo "name: My pages" >> /home/dragon/config/filetypes
echo "text: cat %f -" >> /home/dragon/config/filetypes
open -t mine.man
rm /home/dragon/config/filetypes
shutdown -x
echo $?
man -w shutdown
man -w poweroff
echo done
