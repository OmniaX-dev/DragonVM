#!/bin/wingsh
# wingsh: run_tests.sh runs this as "wingsh shell.w > shell.txt 2>&1" (in /home/test) and compares
# shell.txt with shell.expected. One feature a few lines; what a line should give is in the expected file.
echo start
# Pipes
echo one | cat
echo a b c | cat | cat
false | true ; echo pipe-status $status
true | false ; echo pipe-status $?
alias | cat
echo x | echo y
# && || ; not
true && echo and-yes
false && echo and-no
false || echo or-yes
true || echo or-no
false ; echo semi $status
not true ; echo not $status
! false ; echo bang $status
not not true ; echo not-not $status
false && echo x || echo chain
true && false || echo chain2
# Aliases
alias hi "echo hello"
hi world
alias hi
alias two=echo
two words
alias
unalias hi two
hi ; echo unaliased $status
alias e2 "echo e2 | cat"
e2
alias echo "echo looped"
echo self
unalias echo
alias ll "lsx -l"
alias lsx "echo lsx"
ll /home
unalias ll lsx
alias "a b" x ; echo bad-alias $status
# type
type cd
type cat
type nope ; echo type-status $status
# $(...)
echo $(echo inner)
echo "q $(echo a ; echo b) q"
echo [$(echo a ; echo b)]
echo $(echo nested $(echo deep))
echo $(false) captured $status
# Globs
mkdir g
touch g/a.txt g/b.txt g/c.ds g/.hidden
cd g
echo *.txt
echo ?.ds
echo *
echo .h*
echo nomatch*
echo '*.txt' "*.ds" \*.txt
cd ..
echo g/*.txt
echo /home/test/g/?.txt
echo */*.ds
# ~ and cd -
HOME=/home/test
echo ~ ~/g a~
cd /home
cd /home/test
cd -
pwd
cd -
pwd
cd /nope ; echo cd-status $status
# Files and 2>&1
nope 2>&1 | cat
cat nothere 2>&1 | cat
echo to-file > f.txt
cat f.txt
echo more >> f.txt
cat < f.txt
> empty.txt
cat empty.txt ; echo empty $status
echo err-to-out >&2
nope 2> errors.txt ; cat errors.txt
# source, scripts
echo "echo from-source ; alias sourced \"echo sourced-alias\"" > src.w
source src.w
sourced
echo "#!/bin/wingsh" > hello.w
echo "echo from-script" >> hello.w
/bin/chmod 755 hello.w
./hello.w
wingsh -c "echo dash-c | cat"
# What isn't a line
echo a |
&& echo b
echo "open
echo $(echo
echo a | | b
not
echo end
