#!/bin/wingsh
// wingsh's language: run_tests.sh runs this as "wingsh lang.w one two > lang.txt 2>&1" (in
// /home/test) and compares lang.txt with lang.expected.
echo start
// Variables and expressions
var x = 5
var name = "world"
echo $x $name
x = x * 2 + 1
echo x is $x
x += 4
x++
x--
echo $x
var t = "a" + 1 + 2
echo $t
var n = (1 + 2) * 3 - 10 / 3 % 2
echo $n
var neg = -x + 20
echo $neg
var s = "tab\there \"q\" $name ${name}s"
echo $s
var raw = 'no $name \n'
echo $raw
var c = 3 > 2 && "b" > "a" || false
echo $c
var d = !(1 == 1) or 2 != 2
echo $d
var prod = "5" * 2; echo $prod $(echo captured too)
var cmp = "10" < 9
echo $cmp
// Lists
var list = [1, "two", 3]
echo $list
var count = len(list)
echo count $count first $list
var second = list[1]
var last = list[-1]
echo $second $last
var more = list + [4, 5]
var lm = len(more)
echo more $more has $lm
var letters = "abc"
var b = letters[1]
echo $b
// if / else
if (x > 100) {
	echo big
} else if (x > 10) {
	echo medium
} else {
	echo small
}
if (x == 14) { echo fourteen } else { echo other; echo two commands }
var y = 1; y++; echo y $y
if (false) {
	echo never
}
else {
	echo else on the next line
}
// Loops
var i = 0
while (i < 3) {
	echo while $i
	i++
}
for (var k = 0; k < 5; k++) {
	if (k == 1) { continue }
	if (k == 3) { break }
	echo for $k
}
for (item in list) {
	echo item $item
}
for (var j in 3) { echo number $j }
for (line in $(echo a ; echo b)) {
	echo line $line
}
mkdir lg
touch lg/x.ds lg/y.ds lg/z.txt
for (f in files("lg/*.ds")) {
	echo file $f
}
var none = files("lg/*.nothing")
var ln = len(none)
echo nothing matches: $ln
// Functions
function greet(who) {
	echo hello $who
}
greet there
greet "you all"
function add(a, b) {
	return num(a) + num(b)
}
var sum = add(2, 3)
echo sum $sum
add 4 5 ; echo status $status
function fail() {
	return false
}
fail ; echo fail $status
not fail && echo not-fail
function count_args() {
	echo $args
	return len(args)
}
count_args a b c ; echo args $status
function fact(n) {
	if (n <= 1) { return 1 }
	return n * fact(n - 1)
}
var f6 = fact(6)
echo fact $f6
function local() {
	var inside = "local"
	x = 99
	echo $inside
}
local
echo x after $x
greet piped | cat
type greet
// Built-in functions
var e = exists("lg") && is_dir("lg") && is_file("lg/x.ds") && !exists("lg/no")
echo exists $e
var home = env("HOME")
echo home $home
var r = run("false")
echo run $r
var words = split("a,b,c", ",")
echo $words
var joined = join(words, "-")
echo $joined
var output = $(echo captured)
echo $output
var st = str(42) + "!"
echo $st
// The script's arguments
echo script args $args
// Commands still work: $x, pipes, &&
echo $x | cat && echo and
x=env-var
echo $x and env $(wingsh -c "echo \$x")
// $(...) sees the script's variables (lent as environment variables while its shell starts)
envonly=env-only
var words = "two words"
echo lent $(echo $words) $(echo $envonly)
function inner() {
	var mine = "local"
	echo inner $(echo $mine $words)
}
inner
var pair = [1, 2]
echo list $(echo $pair)
// ... and puts the environment back: a command started afterwards doesn't get them
wingsh -c "echo after [\$words] \$x"
// Mistakes: each stops its own shell
wingsh -c "var a = 1 +"
wingsh -c "var a = nope"
wingsh -c "if (1) {"
wingsh -c "}"
wingsh -c "else {"
wingsh -c "var q = 1 / 0"
wingsh -c "var q = [1][5]"
wingsh -c "var q = \"a\" * 2"
echo "function f() { f }" > deep.w
echo f >> deep.w
wingsh deep.w 2> deep.txt
echo deep $status
var said = $(cat deep.txt)
if (said != "") { echo deep said why }
wingsh -c "var a = 1 = 2"
wingsh -c "status = 1"
wingsh -c "echo before ; var z = missing ; echo after"
echo end
