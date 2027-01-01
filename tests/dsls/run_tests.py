#!/usr/bin/env python3
# Tests for dsls, the DScript language server: talks to bin/dsls over stdio like an editor,
# on the small project in tests/dsls/project. Run from anywhere: tests/dsls/run_tests.py
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
PROJECT = os.path.join(HERE, "project")
MAIN = os.path.join(PROJECT, "main.ds")
SHAPES = os.path.join(PROJECT, "lib", "shapes.ds")


def uri(path):
    return "file://" + path


class Client:
    def __init__(self):
        self.proc = subprocess.Popen([os.path.join(ROOT, "bin", "dsls")], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, cwd=PROJECT)
        self.next_id = 1
        self.diagnostics = {}   # uri -> the last list published

    def send(self, msg):
        body = json.dumps(msg).encode()
        self.proc.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.proc.stdin.flush()

    def read(self):
        length = 0
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError("dsls closed the connection; stderr:\n" + self.proc.stderr.read().decode())
            line = line.strip()
            if not line:
                break
            if line.lower().startswith(b"content-length:"):
                length = int(line.split(b":")[1])
        msg = json.loads(self.proc.stdout.read(length))
        if msg.get("method") == "textDocument/publishDiagnostics":
            self.diagnostics[msg["params"]["uri"]] = msg["params"]["diagnostics"]
        return msg

    def request(self, method, params):
        rid = self.next_id
        self.next_id += 1
        self.send({"jsonrpc": "2.0", "id": rid, "method": method, "params": params})
        while True:
            msg = self.read()
            if msg.get("id") == rid:
                if "error" in msg:
                    raise RuntimeError(method + ": " + json.dumps(msg["error"]))
                return msg["result"]

    def notify(self, method, params):
        self.send({"jsonrpc": "2.0", "method": method, "params": params})

    def sync(self):
        # A request answers after every notification before it was handled (and the analyses
        # they started were published).
        self.request("workspace/symbol", {"query": "\x00"})


passed = 0
failed = 0


def check(name, ok, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print("  ok    " + name)
    else:
        failed += 1
        print("  FAIL  " + name + (": " + detail if detail else ""))


def position(path, text, line, needle, nth=0, offset=0):
    # The LSP position of the nth `needle` on 0-based `line` of `text`.
    l = text.split("\n")[line]
    i = -1
    for _ in range(nth + 1):
        i = l.index(needle, i + 1)
    return {"textDocument": {"uri": uri(path)}, "position": {"line": line, "character": i + offset}}


def definition_is(c, name, path, text, line, needle, target, tline, tneedle, nth=0):
    r = c.request("textDocument/definition", position(path, text, line, needle, nth))
    if r is None:
        check(name, False, "no definition")
        return
    tl = open(target).read().split("\n")[tline]
    want = tl.index(tneedle) if tneedle else 0
    got = (r["uri"], r["range"]["start"]["line"], r["range"]["start"]["character"])
    check(name, got == (uri(target), tline, want), "got %s, expected %s" % (got, (uri(target), tline, want)))


def hover_has(c, name, path, text, line, needle, expected, nth=0):
    r = c.request("textDocument/hover", position(path, text, line, needle, nth))
    value = r["contents"]["value"] if r else ""
    check(name, expected in value, "hover was: " + repr(value))


main_text = open(MAIN).read()
shapes_text = open(SHAPES).read()
c = Client()
c.request("initialize", {"processId": None, "rootUri": uri(PROJECT), "capabilities": {}})
c.notify("initialized", {})
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri(MAIN), "languageId": "dscript", "version": 1, "text": main_text}})
c.sync()

print("diagnostics")
check("no errors in main.ds", c.diagnostics.get(uri(MAIN)) == [], str(c.diagnostics.get(uri(MAIN))))
check("no errors in the included file", c.diagnostics.get(uri(SHAPES)) == [], str(c.diagnostics.get(uri(SHAPES))))

print("definition")
definition_is(c, "struct type", MAIN, main_text, 4, "Point", SHAPES, 2, "Point")
definition_is(c, "field through ->", MAIN, main_text, 8, "y;", SHAPES, 4, "y")
definition_is(c, "field through .", MAIN, main_text, 18, "x", SHAPES, 3, "x")
definition_is(c, "sub", MAIN, main_text, 13, "area", SHAPES, 13, "area")
definition_is(c, "enum", MAIN, main_text, 13, "Color", SHAPES, 8, "Color")
definition_is(c, "enum member", MAIN, main_text, 13, "Blue", SHAPES, 8, "Blue")
definition_is(c, "integer constant", MAIN, main_text, 13, "ORIGIN_X", SHAPES, 10, "ORIGIN_X")
definition_is(c, "string constant", MAIN, main_text, 13, "GREETING", SHAPES, 11, "GREETING")
definition_is(c, "local constant", MAIN, main_text, 13, "units", MAIN, 5, "units")
definition_is(c, "static variable", MAIN, main_text, 7, "calls", MAIN, 6, "calls")
definition_is(c, "local variable", MAIN, main_text, 13, "total", MAIN, 8, "total")
definition_is(c, "parameter", MAIN, main_text, 8, "p", MAIN, 4, "p:")
definition_is(c, "$name in a low block", MAIN, main_text, 10, "total", MAIN, 8, "total")
definition_is(c, "global", MAIN, main_text, 20, "g_count", MAIN, 2, "g_count")
definition_is(c, "#include", MAIN, main_text, 0, "shapes", SHAPES, 0, "")
definition_is(c, "method call", MAIN, main_text, 19, "sum", SHAPES, 5, "sum")
definition_is(c, "this in a method", SHAPES, shapes_text, 5, "this", SHAPES, 5, "sum")
r = c.request("textDocument/definition", position(MAIN, main_text, 13, "ORIGIN_X", 0, 4))
check("position inside a name", r is not None and r["range"]["start"]["line"] == 10, str(r))
r = c.request("textDocument/definition", position(MAIN, main_text, 13, "+"))
check("nothing on an operator", r is None, str(r))

print("hover")
hover_has(c, "sub signature", MAIN, main_text, 13, "area", "sub area(var w: i32, var h: i32 = 2) -> i32")
hover_has(c, "method signature", MAIN, main_text, 19, "sum", "sub Point.sum(var extra: i32) -> i32  // method of Point")
geo_line = shapes_text.split("\n").index("struct Geo {")
definition_is(c, "static sub call", MAIN, main_text, 19, "twice", SHAPES, geo_line + 1, "twice")
definition_is(c, "the struct of a static sub call", MAIN, main_text, 19, "Geo", SHAPES, geo_line, "Geo")
hover_has(c, "static sub signature", MAIN, main_text, 19, "twice", "static sub Geo.twice(var v: i32) -> i32  // static sub of Geo")
hover_has(c, "a struct lists its subs", MAIN, main_text, 4, "Point", "\tsub sum(var extra: i32) -> i32;")
hover_has(c, "priv field", SHAPES, shapes_text, geo_line + 2, "cache", "priv var cache: i32  // field of Geo")
hover_has(c, "priv sub", SHAPES, shapes_text, geo_line + 3, "reset", "priv sub Geo.reset()  // method of Geo")
level_line = shapes_text.split("\n").index("enum Level: u8 { Low = 1, High };")
hover_has(c, "typed enum", SHAPES, shapes_text, level_line, "Level", "enum Level: u8 {\n\tLow = 1,\n\tHigh = 2\n}")
scale_line = shapes_text.split("\n").index("const SCALE: f32 = 1.5 * 2;")
hover_has(c, "f32 constant (folded)", SHAPES, shapes_text, scale_line, "SCALE", "const SCALE: f32 = 3.0")
hover_has(c, "f32 parameter", SHAPES, shapes_text, scale_line + 1, "v *", "var v: f32  // parameter")
hover_has(c, "f32 builtin type", SHAPES, shapes_text, scale_line + 1, "f32 =", "builtin type")
hover_has(c, "struct layout", MAIN, main_text, 4, "Point", "struct Point {  // 8 bytes")
hover_has(c, "field", MAIN, main_text, 8, "y;", "var y: i32  // field of Point at +4")
hover_has(c, "constant value", MAIN, main_text, 13, "ORIGIN_X", "const ORIGIN_X: i32 = 16 (0x10)")
hover_has(c, "string constant", MAIN, main_text, 13, "GREETING", 'const GREETING = "hello"')
hover_has(c, "enum member", MAIN, main_text, 13, "Blue", "Color.Blue = 6")
hover_has(c, "static", MAIN, main_text, 7, "calls", "static var calls: u32  // static, in sub describe")
hover_has(c, "local constant", MAIN, main_text, 13, "units", "const units:")
hover_has(c, "local", MAIN, main_text, 13, "total", "var total: i32  // local")
hover_has(c, "parameter", MAIN, main_text, 8, "p", "var p: Point*  // parameter")
hover_has(c, "builtin type", MAIN, main_text, 2, "u32", "builtin type")
hover_has(c, "where it is declared", MAIN, main_text, 13, "area", "lib/shapes.ds:14")

print("an included file (analyzed through main.ds)")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri(SHAPES), "languageId": "dscript", "version": 1, "text": shapes_text}})
hover_has(c, "parameter in the included file", SHAPES, shapes_text, 14, "w", "var w: i32  // parameter")
syms = c.request("textDocument/documentSymbol", {"textDocument": {"uri": uri(SHAPES)}})
names = sorted(s["name"] for s in syms)
check("document symbols", names == sorted(["Point", "x", "y", "sum", "Color", "Red", "Green", "Blue", "ORIGIN_X", "GREETING", "area", "Geo", "twice", "cache", "reset", "Level", "Low", "High", "SCALE", "grow"]), str(names))
check("a method's container is its struct", any(s["name"] == "sum" and s.get("containerName") == "Point" and s["kind"] == 6 for s in syms), str(syms))
syms = c.request("workspace/symbol", {"query": "are"})
check("workspace symbols", [s["name"] for s in syms] == ["area"], str(syms))

print("completion")


def complete(path, text, line, new_line, version):
    # The labels offered at '|' in new_line (replacing 0-based `line` of text), as being typed.
    lines = text.split("\n")
    character = new_line.index("|")
    lines[line] = new_line.replace("|", "")
    c.notify("textDocument/didChange", {"textDocument": {"uri": uri(path), "version": version}, "contentChanges": [{"text": "\n".join(lines)}]})
    trigger = new_line[character - 1] in ".:>" if character > 0 else False
    context = {"triggerKind": 2, "triggerCharacter": new_line[character - 1]} if trigger else {"triggerKind": 1}
    r = c.request("textDocument/completion", {"textDocument": {"uri": uri(path)}, "position": {"line": line, "character": character}, "context": context})
    items = r["items"] if isinstance(r, dict) else r
    c.notify("textDocument/didChange", {"textDocument": {"uri": uri(path), "version": version + 1}, "contentChanges": [{"text": text}]})
    return items


def completes(name, path, text, line, new_line, expected, exact=True):
    global version
    items = complete(path, text, line, new_line, version)
    version += 2
    labels = sorted(i["label"] for i in items)
    ok = labels == sorted(expected) if exact else all(e in labels for e in expected)
    check(name, ok, "got " + str(labels))
    return items


version = 10
completes("fields and methods through ->", MAIN, main_text, 8, "\tvar total: i32 = p->|", ["x", "y", "sum"])
completes("fields and methods through .", MAIN, main_text, 18, "\tpt.|", ["x", "y", "sum"])
completes("the name being typed", MAIN, main_text, 18, "\tpt.s|", ["sum"])
completes("static subs (Struct.)", MAIN, main_text, 18, "\tGeo.|", ["twice"])
alias_text = main_text.rstrip("\n") + "\nalias G = Geo;\n"
completes("an alias as a scope (Alias::)", MAIN, alias_text, 18, "\tG::|", ["twice"])
completes("static subs through an alias (Alias.)", MAIN, alias_text, 18, "\tG.|", ["twice"])
completes("a struct's scope, without its priv subs", MAIN, main_text, 18, "\tGeo::|", ["twice"])
completes("enum members", MAIN, main_text, 18, "\tvar k = Color.|", ["Red", "Green", "Blue"])
sum_line = shapes_text.split("\n").index("\tsub sum(var extra: i32) -> i32 { return x + this->y + extra; }\t// (x: this->x)")
definition_is(c, "a field without this->", SHAPES, shapes_text, sum_line, "x +", SHAPES, sum_line - 2, "x")
hover_has(c, "a field without this-> (hover)", SHAPES, shapes_text, sum_line, "x +", "field of Point")
completes("a struct's members without this-> (in its subs)", SHAPES, shapes_text, sum_line, "\tsub sum(var extra: i32) -> i32 { return | }", ["x", "y", "sum", "extra"], exact=False)
completes("a static sub's own static subs", SHAPES, shapes_text, geo_line + 1, "\tstatic sub twice(var v: i32) -> i32 { return tw| }", ["twice"], exact=False)
completes("priv members in the struct's own subs", SHAPES, shapes_text, geo_line + 3, "\tpriv sub reset() { this->| }", ["cache", "reset"])
completes("the type of a call", MAIN, main_text, 18, "\tvar n = describe(&pt)|", ["describe"], exact=False)
completes("locals, statics and local constants", MAIN, main_text, 13, "\treturn |", ["total", "calls", "units", "p", "area", "g_count", "describe", "Point", "return"], exact=False)
items = complete(MAIN, main_text, 18, "\tto|", version)
version += 2
check("not the locals of other subs", "total" not in [i["label"] for i in items], str([i["label"] for i in items]))
items = completes("types only after ':'", MAIN, main_text, 18, "\tvar q: |", ["Point", "Geo", "Color", "Level", "i32", "string"], exact=False)
check("types only after ':' (no subs)", not any(i["label"] in ("area", "pt", "return") for i in items), str([i["label"] for i in items]))
completes("nothing in a comment", MAIN, main_text, 18, "\t// pt.|", [])
completes("nothing in a string", MAIN, main_text, 18, "\tvar s = \"pt.|", [])
items = completes("a sub's signature", MAIN, main_text, 18, "\tare|", ["area"])
check("a sub's signature", bool(items) and items[0].get("detail") == "sub area(var w: i32, var h: i32 = 2) -> i32", str(items[:1]))
items = completes("constexpr after if", MAIN, main_text, 18, "\tif con|", ["constexpr"], exact=False)
check("constexpr first", any(i["label"] == "constexpr" and i["sortText"].startswith("0") for i in items), str(items[:3]))
items = completes("condition built-ins in if constexpr (...)", MAIN, main_text, 18, "\tif constexpr (is_one_of(i32, u8) or is_|", ["is_integer", "is_one_of", "is_unsigned"], exact=False)
check("a condition built-in's signature", any(i["label"] == "is_one_of" and i.get("detail") == "is_one_of(T, T...)" for i in items), str([i for i in items if i["label"] == "is_one_of"]))
items = complete(MAIN, main_text, 18, "\tif (is_|", version)
version += 2
check("no condition built-ins in other code", "is_integer" not in [i["label"] for i in items], str([i["label"] for i in items]))
completes("where after template(...)", MAIN, main_text, 18, "template(T, optional U) wh|", ["where"], exact=False)
completes("optional in template(...)", MAIN, main_text, 18, "template(T, opt|", ["optional"], exact=False)
completes("condition built-ins in a where", MAIN, main_text, 18, "template(T) where is_integer(T) and has_|", ["has_method", "has_field"], exact=False)
items = complete(MAIN, main_text, 18, "template(T) where is_integer(T) { sub f() { is_|", version)
version += 2
check("no condition built-ins after the where", "is_integer" not in [i["label"] for i in items], str([i["label"] for i in items]))

completes("value_type after ':'", MAIN, main_text, 18, "\tvar q: valu|", ["value_type"], exact=False)
vt_text = main_text.replace("\tg_count++;", "\tvar vt: value_type(g_count * 2) = 1;\n\tg_count++;")
c.notify("textDocument/didChange", {"textDocument": {"uri": uri(MAIN), "version": version}, "contentChanges": [{"text": vt_text}]})
c.sync()
hover_has(c, "value_type's type", MAIN, vt_text, 20, "value_type", "value_type(...): u32")
c.notify("textDocument/didChange", {"textDocument": {"uri": uri(MAIN), "version": version + 1}, "contentChanges": [{"text": main_text}]})
c.sync()
version += 2

bag_text = main_text.rstrip("\n") + """
struct Bag {
	var first: Point;
	var pts: Point[4];
	sub operator[](var i: u32) -> ref Point { return pts[i]; }
	sub fill() {
		var n: i32 = 0;
	}
};
"""
bag_line = bag_text.split("\n").index("\t\tvar n: i32 = 0;")
completes("a field without this-> (a chain)", MAIN, bag_text, bag_line, "\t\tfirst.|", ["x", "y", "sum"])
completes("a struct's operator[] (what it returns)", MAIN, bag_text, bag_line, "\t\tvar o: Bag; o[0].|", ["x", "y", "sum"])
completes("an array field without this->, indexed", MAIN, bag_text, bag_line, "\t\tpts[1].|", ["x", "y", "sum"])
completes("a for-in variable on the line being typed", MAIN, bag_text, bag_line, "\t\tfor (ref e in pts) e.|", ["x", "y", "sum"])
completes("... in a call", MAIN, bag_text, bag_line, "\t\tfor (const ref e in pts) area(e.|", ["x", "y", "sum"])
items = complete(MAIN, bag_text, bag_line, "\t\tfor (auto e in 0..3) |", version)
version += 2
labels = [i["label"] for i in items]
check("a for-in's own variables aren't offered", "e" in labels and not any(l.startswith("__forin") for l in labels), str(labels))

alias_text = bag_text.replace("\tvar first: Point;", "\talias Pt = Point;\n\tpriv alias Raw = Point*;\n\tvar first: Point;").replace("\t\tvar n: i32 = 0;", "\t\talias Num = i32;\n\t\talias Shape = Geo;\n\t\tvar n: i32 = 0;")
num_line = alias_text.split("\n").index("\t\tvar n: i32 = 0;")
completes("a struct's aliases (Struct::)", MAIN, alias_text, 18, "\tvar q: Bag::|", ["Pt"])
items = completes("a struct's aliases in its subs (types)", MAIN, alias_text, num_line, "\t\tvar q: |", ["Pt", "Raw", "Num", "Shape"], exact=False)
completes("a local alias of a struct as a scope", MAIN, alias_text, num_line, "\t\tShape::|", ["twice"])
keep_text = main_text.rstrip("\n") + """
struct Keep {
	priv var secret: i32;
	priv sub hidden() {}
	sub run() {
		var f: sub(ref Keep) = sub(var k: ref Keep) {
			k.secret = 1;
		};
	}
};
"""
keep_line = keep_text.split("\n").index("\t\t\tk.secret = 1;")
completes("priv members in a lambda of the struct's sub", MAIN, keep_text, keep_line, "\t\t\tk.|", ["secret", "hidden", "run"])
completes("... not outside the struct", MAIN, keep_text, 18, "\tvar kk: Keep; kk.|", ["run"])

print("editing (unsaved buffers)")
broken = main_text.replace("p->x + p->y", "p->x + p->zz")
c.notify("textDocument/didChange", {"textDocument": {"uri": uri(MAIN), "version": 2}, "contentChanges": [{"text": broken}]})
c.sync()
diags = c.diagnostics.get(uri(MAIN), [])
check("error as you type", len(diags) == 1 and "has no field 'zz'" in diags[0]["message"] and diags[0]["range"]["start"]["line"] == 8, str(diags))
if diags:
    start = diags[0]["range"]["start"]["character"]
    check("error range is the name", broken.split("\n")[8][start:diags[0]["range"]["end"]["character"]] == "zz", str(diags[0]["range"]))
definition_is(c, "the other subs still work", MAIN, broken, 18, "pt", MAIN, 17, "pt")
two_errors = broken.replace("pt.x = 1;", "pt.x = undefined_name;")
c.notify("textDocument/didChange", {"textDocument": {"uri": uri(MAIN), "version": 3}, "contentChanges": [{"text": two_errors}]})
c.sync()
check("an error per sub", len(c.diagnostics.get(uri(MAIN), [])) == 2, str(c.diagnostics.get(uri(MAIN))))
new_shapes = shapes_text.replace("\tvar y: i32 = 7;\n", "\tvar y: i32 = 7;\n\tvar zz: i32;\n")
c.notify("textDocument/didChange", {"textDocument": {"uri": uri(SHAPES), "version": 2}, "contentChanges": [{"text": new_shapes}]})
c.notify("textDocument/didChange", {"textDocument": {"uri": uri(MAIN), "version": 4}, "contentChanges": [{"text": broken}]})
c.sync()
check("an unsaved change in an included file is used", c.diagnostics.get(uri(MAIN)) == [], str(c.diagnostics.get(uri(MAIN))))
c.notify("textDocument/didChange", {"textDocument": {"uri": uri(MAIN), "version": 5}, "contentChanges": [{"text": "sub main() { var x: i32 = ; }"}]})
c.sync()
diags = c.diagnostics.get(uri(MAIN), [])
check("syntax error", len(diags) == 1 and diags[0]["range"]["start"]["line"] == 0, str(diags))

c.request("shutdown", None)
c.notify("exit", None)
code = c.proc.wait(timeout=10)
check("shutdown and exit", code == 0, "exit code %d" % code)

# A compiled library: its names lead to its sources, whatever directory it was built from and
# whatever directory the server runs in.
with tempfile.TemporaryDirectory() as tmp:
    tmp = os.path.realpath(tmp)
    os.makedirs(os.path.join(tmp, "sdk", "src"))
    os.makedirs(os.path.join(tmp, "sdk", "lib"))
    lib_source = os.path.join(tmp, "sdk", "src", "geo.ds")
    with open(lib_source, "w") as f:
        f.write("namespace Geo {\n\tsub area(w: i32, h: i32) -> i32 {\n\t\treturn w * h;\n\t}\n}\n")
    subprocess.run([os.path.join(ROOT, "bin", "dsc"), "--lib", "src/geo.ds", "-o", "lib/geo.dlib"], cwd=os.path.join(tmp, "sdk"), check=True)
    app = os.path.join(tmp, "app.ds")
    app_text = "#import(\"geo\")\nsub main() -> i32 {\n\treturn Geo::area(2, 3);\n}\n"
    with open(app, "w") as f:
        f.write(app_text)
    with open(os.path.join(tmp, "dsls.json"), "w") as f:
        json.dump({"args": ["-L", "sdk/lib"]}, f)
    c = Client()
    c.request("initialize", {"processId": None, "rootUri": uri(tmp), "capabilities": {}})
    c.notify("initialized", {})
    c.notify("textDocument/didOpen", {"textDocument": {"uri": uri(app), "languageId": "dscript", "version": 1, "text": app_text}})
    c.sync()
    check("a program using a library has no errors", c.diagnostics.get(uri(app)) == [], str(c.diagnostics.get(uri(app))))
    definition_is(c, "go to definition into a library's sources", app, app_text, 2, "area", lib_source, 1, "area")
    c.request("shutdown", None)
    c.notify("exit", None)
    c.proc.wait(timeout=10)
# Templates: their structs and subs are completed (ns::), an instance's methods too (b.).
with tempfile.TemporaryDirectory() as tmp:
    tpl = os.path.join(tmp, "tpl.ds")
    tpl_text = ("namespace ns {\n\ttemplate(T) {\n\t\tstruct Box { var v: T; sub get() -> T { return this->v; } }\n"
                "\t\tsub make(var v: T) -> Box<T> { var b: Box<T>; b.v = v; return b; }\n\t}\n}\n"
                "sub main() -> i32 {\n\tvar b: ns::Box<i32>;\n\treturn 0;\n}\n")
    with open(tpl, "w") as f:
        f.write(tpl_text)
    c = Client()
    c.request("initialize", {"processId": None, "rootUri": uri(tmp), "capabilities": {}})
    c.notify("initialized", {})
    c.notify("textDocument/didOpen", {"textDocument": {"uri": uri(tpl), "languageId": "dscript", "version": 1, "text": tpl_text}})
    c.sync()
    completes("a namespace's templates (ns::)", tpl, tpl_text, 8, "\tns::|", ["Box", "make"])
    completes("a template instance's methods (b.)", tpl, tpl_text, 8, "\tb.|", ["v", "get"])
    # In the template: its parameter (here: i32), Box<i32> as a type, this-> while the line is broken.
    hover_has(c, "a template's parameter in its body", tpl, tpl_text, 2, "T", "template parameter")
    definition_is(c, "a template's parameter: its declaration", tpl, tpl_text, 2, "T", tpl, 1, "T")
    hover_has(c, "a template struct's instance as a type", tpl, tpl_text, 7, "Box", "struct ns::Box<i32>")
    # A template nothing instantiates: analyzed with stand-in arguments (its syntax errors reported).
    lone = os.path.join(tmp, "lone.ds")
    lone_text = ("template(T) where is_integer(T) {\n\tsub twice(var n: T) -> T {\n\t\tvar acc: T = n;\n\t\treturn acc + n;\n\t}\n"
                 "\tstruct Pair {\n\t\tvar a: T;\n\t\tsub sum() -> T {\n\t\t\treturn this->a;\n\t\t}\n\t}\n}\n")
    with open(lone, "w") as f:
        f.write(lone_text)
    c.notify("textDocument/didOpen", {"textDocument": {"uri": uri(lone), "languageId": "dscript", "version": 1, "text": lone_text}})
    c.sync()
    hover_has(c, "a template nothing instantiates: its locals", lone, lone_text, 3, "acc", "var acc: i32")
    definition_is(c, "a template nothing instantiates: go to a local", lone, lone_text, 3, "acc", lone, 2, "acc")
    completes("this-> in a template's method (a broken line)", lone, lone_text, 8, "\t\t\treturn this->|;", ["a", "sum"])
    hover_has(c, "a template nothing instantiates: its parameter", lone, lone_text, 2, "T", "analyzed with i32")
    broken = lone_text.replace("return acc + n;", "return acc +;")
    c.notify("textDocument/didChange", {"textDocument": {"uri": uri(lone), "version": 2}, "contentChanges": [{"text": broken}]})
    c.sync()
    check("a template nothing instantiates: its syntax errors", len(c.diagnostics.get(uri(lone), [])) == 1, str(c.diagnostics.get(uri(lone))))
    c.request("shutdown", None)
    c.notify("exit", None)
    c.proc.wait(timeout=10)
# A library's sources (<name>/src with <name>/lib next to it): analyzed together, as dsc builds them
# (a template sub of one file called with explicit arguments in another: equals<T>(a, b)).
with tempfile.TemporaryDirectory() as tmp:
    src = os.path.join(tmp, "mylib", "src")
    os.makedirs(src)
    os.makedirs(os.path.join(tmp, "mylib", "lib"))
    a_path = os.path.join(src, "a_compare.ds")
    b_path = os.path.join(src, "b_use.ds")
    with open(a_path, "w") as f:
        f.write("namespace q {\n\ttemplate(T) {\n\t\tsub same(var a: T, var b: T) -> bool { return a == b; }\n\t}\n}\n")
    b_text = "namespace q {\n\tsub both(var x: u32, var y: u32) -> bool {\n\t\treturn same<u32>(x, y);\n\t}\n}\n"
    with open(b_path, "w") as f:
        f.write(b_text)
    c = Client()
    c.request("initialize", {"processId": None, "rootUri": uri(tmp), "capabilities": {}})
    c.notify("initialized", {})
    c.notify("textDocument/didOpen", {"textDocument": {"uri": uri(b_path), "languageId": "dscript", "version": 1, "text": b_text}})
    c.sync()
    check("a library file: no errors (its library's other files analyzed with it)", c.diagnostics.get(uri(b_path)) == [], str(c.diagnostics.get(uri(b_path))))
    definition_is(c, "a library file: go to a sub of another file of the library", b_path, b_text, 2, "same", a_path, 2, "same")
    c.request("shutdown", None)
    c.notify("exit", None)
    c.proc.wait(timeout=10)
import shutil

# dsls --host-call: DragonOS's Phoenix Neo's checks (a host call; src/tools/HostCall.hpp). A guest of
# our own answers its file requests from a folder (the guest's /).
import struct


class Guest:
    def __init__(self, root):
        self.root = root
        self.proc = subprocess.Popen([os.path.join(ROOT, "bin", "dsls"), "--host-call", "/"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.stats = self.reads = self.read_bytes = 0

    def send(self, m):
        self.proc.stdin.write(struct.pack(">I", len(m)) + m)
        self.proc.stdin.flush()

    def recv(self):
        head = self.proc.stdout.read(4)
        if len(head) < 4:
            raise RuntimeError("dsls --host-call ended")
        return self.proc.stdout.read(struct.unpack(">I", head)[0])

    def check(self, cid, cwd, args, texts=None):
        self.stats = self.reads = self.read_bytes = 0
        self.asked = []
        for path, text in (texts or {}).items():
            data = text.encode()
            for at in range(0, max(len(data), 1), 30000):       # (in pieces: T, then A)
                self.send(b"Q" + (b"T " if at == 0 else b"A ") + path.encode() + b"\n" + data[at:at + 30000])
        self.send(b"QC " + cid.encode() + b"\n" + "\n".join([cwd] + args).encode())
        lines = self.answer(cid)
        return lines[0], [l.split("\t") for l in lines[1:] if l]

    def definition(self, cid, path, line, column):
        self.stats = self.reads = self.read_bytes = 0
        self.send(b"QG " + cid.encode() + b"\n" + ("%s\t%d\t%d" % (path, line, column)).encode())
        return self.answer(cid)[0]

    def hover(self, cid, path, line, column):
        self.stats = self.reads = self.read_bytes = 0
        self.send(b"QH " + cid.encode() + b"\n" + ("%s\t%d\t%d" % (path, line, column)).encode())
        return "\n".join(self.answer(cid)).rstrip("\n")

    def complete(self, cid, path, line, column, asked, cwd, args, texts):
        self.stats = self.reads = self.read_bytes = 0
        self.asked = []
        for p, text in texts.items():
            self.send(b"QT " + p.encode() + b"\n" + text.encode())
        self.send(b"QK " + cid.encode() + b"\n" + "\n".join(["%s\t%d\t%d\t%d" % (path, line, column, asked), cwd] + args).encode())
        lines = [l for l in self.answer(cid) if l]
        return lines[0], [l.split("\t") for l in lines[1:]]

    def answer(self, cid):
        answer = b""
        while True:
            m = self.recv()
            kind = m[:1]
            if kind == b"S":
                self.stats += 1
                self.asked.append(m[1:].decode())
                h = self.root + m[1:].decode()
                t = 1 if os.path.isfile(h) else 2 if os.path.isdir(h) else -2
                self.send(b"a" + struct.pack(">iI", t, os.path.getsize(h) if t == 1 else 0))
            elif kind == b"R":
                self.reads += 1
                off, most = struct.unpack(">II", m[1:9])
                try:
                    with open(self.root + m[9:].decode(), "rb") as f:
                        f.seek(off)
                        d = f.read(most)
                    self.read_bytes += len(d)
                    self.send(b"a" + struct.pack(">i", len(d)) + d)
                except OSError:
                    self.send(b"a" + struct.pack(">i", -2))
            elif kind == b"D":
                head, _, body = m[1:].partition(b"\n")
                answer += body
                if head.split()[1] == b"0":
                    check("an answer is for its id", head.split()[0].decode() == cid, head.decode())
                    break
        return answer.decode().split("\n")

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=10)


with tempfile.TemporaryDirectory() as tmp:
    tmp = os.path.realpath(tmp)
    os.makedirs(os.path.join(tmp, "p", "lib"))
    os.makedirs(os.path.join(tmp, "lib"))
    for name in ("main.ds",):
        with open(os.path.join(PROJECT, name)) as f:
            main_text = f.read()
        with open(os.path.join(tmp, "p", name), "w") as f:
            f.write(main_text)
    with open(SHAPES) as f:
        shapes_text = f.read()
    with open(os.path.join(tmp, "p", "lib", "shapes.ds"), "w") as f:
        f.write(shapes_text)
    g = Guest(tmp)
    status, problems = g.check("1", "/p", ["main.ds", "-I", "lib", "-o", "main.drx", "-O"])
    check("host call: a program without problems", status.startswith("ok ") and problems == [], status + str(problems))
    broken = main_text.replace("pt.x = 1;", "pt.zz = 1;") + "\n// " + "x" * 70000 + "\n"
    status, problems = g.check("2", "/p", ["main.ds", "-I", "lib"], {"/p/main.ds": broken})
    check("host call: an unsaved text (in pieces): its error, line and file", len(problems) == 1 and problems[0][0] == "1" and problems[0][1] == "19"
          and problems[0][3] == "/p/main.ds" and "has no field 'zz'" in problems[0][4], str(problems))
    status, problems = g.check("3", "/p", ["main.ds", "-I", "lib"])
    check("host call: the texts count for one check only", problems == [], str(problems))
    # A library in the guest's /lib: read once, then kept while its size is the same. (Built where the
    # guest can't see its sources: where they could be is looked for, and not found.)
    geo = tempfile.mkdtemp()
    os.makedirs(os.path.join(geo, "extra", "ds", "libs", "geo", "src"))
    with open(os.path.join(geo, "extra", "ds", "libs", "geo", "src", "geo.ds"), "w") as f:
        f.write("namespace Geo {\n\tsub area(w: i32, h: i32) -> i32 {\n\t\treturn w * h;\n\t}\n}\n")
    subprocess.run([os.path.join(ROOT, "bin", "dsc"), "--lib", "src/geo.ds", "-o", os.path.join(tmp, "lib", "geo.dlib")], cwd=os.path.join(geo, "extra", "ds", "libs", "geo"), check=True)
    with open(os.path.join(tmp, "p", "app.ds"), "w") as f:
        f.write("#import(\"geo\")\nsub main() -> i32 {\n\treturn Geo::area(2, 3);\n}\n")
    status, problems = g.check("4", "/p", ["app.ds"])
    dlib = os.path.getsize(os.path.join(tmp, "lib", "geo.dlib"))
    check("host call: a library from /lib (-L /lib, as DragonOS's dsc)", status.startswith("ok ") and problems == [] and g.read_bytes >= dlib, status + str(problems) + " %d" % g.read_bytes)
    first_stats = g.stats
    status, problems = g.check("5", "/p", ["app.ds"], {"/p/app.ds": "#import(\"geo\")\nsub main() -> i32 {\n\treturn Geo::area(2);\n}\n"})
    check("host call: the library kept (not read again)", g.read_bytes == 0 and len(problems) == 1, "%d bytes, %s" % (g.read_bytes, problems))
    check("host call: paths outside the project that weren't there aren't asked again", g.stats < first_stats, "%d, then %d" % (first_stats, g.stats))
    with open(os.path.join(geo, "extra", "ds", "libs", "geo", "src", "geo.ds"), "a") as f:
        f.write("namespace Geo {\n\tsub twice(n: i32) -> i32 {\n\t\treturn n * 2;\n\t}\n}\n")
    subprocess.run([os.path.join(ROOT, "bin", "dsc"), "--lib", "src/geo.ds", "-o", os.path.join(tmp, "lib", "geo.dlib")], cwd=os.path.join(geo, "extra", "ds", "libs", "geo"), check=True)
    status, problems = g.check("6", "/p", ["app.ds"], {"/p/app.ds": "#import(\"geo\")\nsub main() -> i32 {\n\treturn Geo::twice(2);\n}\n"})
    check("host call: a library rebuilt (another size) is read again", g.read_bytes > 0 and problems == [], "%d bytes, %s" % (g.read_bytes, problems))
    # Go to a definition (G): in the program; in a library without its sources; with them in
    # /share/src/<library> (as arc --dev puts them: the paths as in its source package).
    with open(os.path.join(tmp, "p", "app.ds"), "w") as f:
        f.write("#import(\"geo\")\nsub half(var n: i32) -> i32 {\n\treturn n / 2;\n}\nsub main() -> i32 {\n\treturn half(Geo::twice(2));\n}\n")
    status, problems = g.check("9", "/p", ["app.ds"])
    check("host call: G: a sub of the program", g.definition("10", "/p/app.ds", 6, 9) == "ok /p/app.ds\t2\t5", g.definition("10b", "/p/app.ds", 6, 9))
    answer = g.definition("11", "/p/app.ds", 6, 20)
    check("host call: G: a library's sub without its sources: nosource", answer.startswith("nosource geo\t"), answer)
    check("host call: G: nothing there", g.definition("12", "/p/app.ds", 1, 1) == "none", g.definition("12b", "/p/app.ds", 1, 1))
    os.makedirs(os.path.join(tmp, "share", "src", "geo", "libs", "geo", "src"))
    shutil.copy(os.path.join(geo, "extra", "ds", "libs", "geo", "src", "geo.ds"), os.path.join(tmp, "share", "src", "geo", "libs", "geo", "src", "geo.ds"))
    status, problems = g.check("13", "/p", ["app.ds"])
    answer = g.definition("14", "/p/app.ds", 6, 20)
    check("host call: G: into /share/src/<library> (arc --dev)", answer == "ok /share/src/geo/libs/geo/src/geo.ds\t7\t6", answer)
    status, problems = g.check("15", "/p", ["app.ds"])
    check("host call: what is under /share/src/<library> isn't asked again", not any(x.startswith("/share/src/geo/") for x in g.asked), str(g.asked))
    # H: what a name is; a library's own check (its source.txt's line, in /share/src/<library>), kept
    # with the program's: G and H in its files, the program's still answered.
    answer = g.hover("16", "/p/app.ds", 6, 9)
    check("host call: H: a sub of the program", answer.startswith("ok 6\t9\t4\t/p/app.ds\t2\n") and "half(var n: i32) -> i32" in answer, answer)
    check("host call: H: nothing there", g.hover("17", "/p/app.ds", 4, 1) == "none", g.hover("17b", "/p/app.ds", 4, 1))
    lib = "/share/src/geo/libs/geo/src/geo.ds"
    check("host call: H: a library's file before its check: none", g.hover("18", lib, 8, 10) == "none", g.hover("18b", lib, 8, 10))
    status, problems = g.check("19", "/share/src/geo", ["libs/geo/src/geo.ds", "--lib", "--shared", "-o", "geo.dlib", "-O", "--arch", "dragon1"])
    check("host call: a library's check from its /share/src folder", status.startswith("ok ") and problems == [], status + str(problems))
    answer = g.definition("20", lib, 8, 10)
    check("host call: G in a library's file", answer.startswith("ok " + lib + "\t7\t"), answer)
    answer = g.hover("21", lib, 8, 10)
    check("host call: H in a library's file", answer.startswith("ok 8\t10\t1\t" + lib + "\t7\n") and "n: i32" in answer, answer)
    check("host call: the program's check is still kept", g.definition("22", "/p/app.ds", 6, 9) == "ok /p/app.ds\t2\t5", g.definition("22b", "/p/app.ds", 6, 9))
    # K: completion, with the line being typed (it doesn't parse: checked again closed at the cursor).
    typed = "#import(\"geo\")\nstruct Point {\n\tvar x: i32;\n\tvar y: i32;\n\tsub len() -> i32 { return x + y; }\n};\nsub main() -> i32 {\n\tvar pt: Point;\n\tvar total: i32 = 0;\n\tpt.\n\treturn 0;\n}\n"
    head, items = g.complete("23", "/p/app.ds", 10, 5, 0, "/p", ["app.ds"], {"/p/app.ds": typed})
    names = [i[0] for i in items]
    check("host call: K: a struct's members after '.'", head == "ok 5" and sorted(names) == ["len", "x", "y"] and dict((i[0], i[1]) for i in items) == {"len": "m", "x": "d", "y": "d"}, head + str(items))
    check("host call: K: a member's declaration", any(i[0] == "len" and "len() -> i32" in i[2] for i in items), str(items))
    head, items = g.complete("24", "/p/app.ds", 10, 4, 1, "/p", ["app.ds"], {"/p/app.ds": typed.replace("\tpt.\n", "\tto\n")})
    check("host call: K: a name begun: the local that starts so first", head == "ok 2" and items and items[0][0] == "total" and items[0][1] == "v", head + str(items[:5]))
    head, items = g.complete("25", "/p/app.ds", 10, 7, 0, "/p", ["app.ds"], {"/p/app.ds": typed.replace("\tpt.\n", "\tGeo::\n")})
    check("host call: K: a library's namespace after '::'", head == "ok 7" and {"area", "twice"} <= set(i[0] for i in items) and all(i[1] == "f" for i in items), head + str(items))
    head, items = g.complete("26", "/p/app.ds", 10, 7, 1, "/p", ["app.ds"], {"/p/app.ds": typed.replace("\tpt.\n", "\t// pt.\n")})
    check("host call: K: in a comment: none", head == "none", head + str(items))
    head, items = g.complete("27", "/p/app.ds", 10, 5, 0, "/p", ["app.ds"], {})
    check("host call: K: without the file's text: none", head == "none", head + str(items))
    broken = "#import(\"geo\")\nsub half(var n: i32) -> i32 {\n\treturn n / 2;\n}\nsub main() -> i32 {\n\treturn half(Geo::twice(2)) +;\n\n}\n"
    status, problems = g.check("28", "/p", ["app.ds"], {"/p/app.ds": broken})
    head, items = g.complete("29", "/p/app.ds", 7, 1, 1, "/p", ["app.ds"], {"/p/app.ds": broken})
    check("host call: K: a program that doesn't parse: the last check's that did", head == "ok 1" and "half" in [i[0] for i in items], head + str(items[:5]))
    other = typed.replace("\tpt.\n", "\tstd::ou\n\tto\n")
    head, items = g.complete("30", "/p/app.ds", 11, 4, 1, "/p", ["app.ds"], {"/p/app.ds": other})
    check("host call: K: another line that doesn't parse: without it too (the locals are there)", head == "ok 2" and items and items[0][0] == "total", head + str(items[:5]))
    # A library's files together (--lib), as a source package's dsc line.
    os.makedirs(os.path.join(tmp, "q"))
    with open(os.path.join(tmp, "q", "a.ds"), "w") as f:
        f.write("namespace q {\n\ttemplate(T) {\n\t\tsub same(var a: T, var b: T) -> bool { return a == b; }\n\t}\n}\n")
    with open(os.path.join(tmp, "q", "b.ds"), "w") as f:
        f.write("namespace q {\n\tsub both(var x: u32, var y: u32) -> bool {\n\t\treturn same<u32>(x, y);\n\t}\n}\n")
    status, problems = g.check("7", "/q", ["a.ds", "b.ds", "--lib", "-o", "q.dlib"])
    check("host call: a library's files together (--lib)", status.startswith("ok ") and problems == [], status + str(problems))
    status, problems = g.check("8", "/q", ["-o", "x.drx"])
    check("host call: no file: fail", status.startswith("fail "), status)
    g.close()
    check("host call: it ends when the guest goes", g.proc.returncode is not None)
    shutil.rmtree(geo)

print("%d passed, %d failed" % (passed, failed))
sys.exit(1 if failed else 0)
