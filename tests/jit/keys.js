// x[y] where y is a name, the same each time or not: machine code remembers
// the name and where it was found.
function eq(name, got, want) {
    got = JSON.stringify(got); want = JSON.stringify(want);
    if (got !== want) throw Error(name + ": " + got + ", not " + want);
}
const T = "date", N = "value", M = "say";
class A { constructor(i) { this.date = "d" + i; this.value = i; } say(x) { return this.value + x; } }
class B extends A { get value2() { return 7; } say(x) { return "b" + super.say(x); } }
const read = o => o[T];
const both = o => o[T] + o[N];
const call = (o, x) => o[M](x);
const any = (o, k) => o[k];
const own = (() => { const k = "in" + "side"; return o => o[k]; })();
const loop = (o, ks) => { let s = ""; for (const k of ks) s += o[k] + ","; return s; };
function run(turn) {
    for (let i = 0; i < 30; i++) {
        eq("read", read({ date: i, a: 1 }), i);
        eq("shapes", read(i % 3 ? { b: 1, date: i } : { c: 1, d: 2, date: i }), i);
        eq("both", both(new A(i)), "d" + i + i);
        eq("method", [call(new A(i), 1), call(new B(i), 1)], [i + 1, "b" + (i + 1)]);
        eq("missing", read({}) === undefined, true);
        eq("made", own({ inside: i }), i);
        eq("names", any({ a: 1, b: 2, c: 3 }, "abc"[i % 3]), i % 3 + 1);
        eq("a name of its own", any({ ["k" + i]: i }, "k" + i), i);
        eq("numbers", [any([5, 6, 7], i % 3), any({ 1: "x", 2: "y" }, i % 2 + 1)], [5 + i % 3, i % 2 ? "y" : "x"]);
        eq("number as text", [any([5, 6, 7], "" + i % 3), any([1, 2], "length")], [5 + i % 3, 2]);
        eq("of text", [any("abc", "length"), any("abc", 1), any("abc", "at").call("xyz", 0)], [3, "b", "x"]);
        eq("typed", [any(new Uint8Array([9, 8]), i % 2), any(new Uint8Array(3), "length"), any(new Uint8Array(3), "NaN") === undefined],
           [i % 2 ? 8 : 9, 3, true]);
        eq("getter", any(new B(i), "value2"), 7);
        eq("proxy", any(new Proxy({}, { get: (t, k) => "p" + k }), T), "pdate");
        eq("loop", loop({ a: 1, b: "x", c: null }, ["a", "b", "c", "d"]), "1,x,null,undefined,");
    }
    for (const bad of [null, undefined]) {
        try { read(bad); throw Error("read"); } catch (e) { eq("of nothing", e instanceof TypeError, true); }
    }
    // a prototype that changes, and a value that does
    const o = new A(1);
    for (let i = 0; i < 20; i++) call(o, 1);
    const was = A.prototype.say;
    A.prototype.say = () => "new";
    eq("changed", call(o, 1), "new");
    A.prototype.say = was;
    eq("and back", call(o, 1), 2);
    o.say = () => "own";
    eq("one of its own", call(o, 1), "own");
    delete o.date;
    A.prototype.date = "p";
    eq("deleted", read(o), "p");
    delete A.prototype.date;
    eq("symbol", any({ [Symbol.iterator]: 5 }, Symbol.iterator), 5);
    // the text of a name not changed under what remembers it
    let k = "da"; k += "te";
    eq("grown", [any({ date: 1 }, k), any({ date: 1 }, k)], [1, 1]);
    k += "s";
    eq("grown on", any({ date: 1, dates: 2 }, k), 2);
}
for (let turn = 0; turn < 30; turn++) run(turn);
