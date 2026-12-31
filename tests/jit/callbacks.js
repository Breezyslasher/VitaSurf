// The page's functions that the array built-ins call for each item: their
// frame is one for all the calls of a built-in (JSRepeat).
function eq(name, got, want) {
    got = JSON.stringify(got); want = JSON.stringify(want);
    if (got !== want) throw Error(name + ": " + got + ", not " + want);
}
const list = Array.from({ length: 60 }, (_, i) => ({ n: i, s: "s" + i % 7, v: i % 5 ? i / 2 : null }));
function round(turn) {
    eq("filter", list.filter(e => e && null != e.v).length, 48);
    eq("filter ==", list.filter(e => e.v == null).map(e => e.n / 5), [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]);
    eq("map", list.map(e => e.n * 2).slice(0, 4), [0, 2, 4, 6]);
    eq("index and list", list.map((e, i, a) => a === list && i === e.n).every(x => x), true);
    eq("this", list.map(function (e) { return this.k + e.n; }, { k: 3 }).slice(0, 3), [3, 4, 5]);
    eq("no arguments", list.map(function () { return arguments.length; }).slice(0, 3), [3, 3, 3]);
    eq("more arguments", list.map((a, b, c, d) => d === undefined).includes(false), false);
    eq("locals", list.map(e => { let x; const y = x; x = e.n; return y === undefined ? x : -1; }).indexOf(-1), -1);
    eq("arguments written", list.map(e => { e = e.n; return e; })[5], 5);
    eq("rest", list.map((...r) => r.length)[1], 3);
    eq("closures", list.map(e => () => e.n).map(f => f())[31], 31);
    eq("reduce", list.reduce((a, e) => a + e.n, 0), 1770);
    eq("reduceRight", list.reduceRight((a, e) => a + e.n, "").slice(0, 6), "595857");
    eq("find", list.find(e => e.n === 40).n, 40);
    eq("findLastIndex", list.findLastIndex(e => e.s === "s0"), 56);
    eq("some", list.some(e => e.n > 58), true);
    let t = 0;
    list.forEach(e => { t += e.n; });
    eq("forEach", t, 1770);
    const m = new Map(list.map(e => [e.s, e.n]));
    t = "";
    m.forEach((v, k) => { t += k + v; });
    eq("Map.forEach", t, "s056s157s258s359s453s554s655");
    // one built-in's function calling another, and itself
    const deep = d => d ? [1, 2].map(x => deep(d - 1)).reduce((a, b) => a + b, 0) : 1;
    eq("nested", deep(5), 32);
    // out of the machine code half way: another type, a throw, a getter
    const mixed = [1, 2.5, "3", null, undefined, true, 4n, { valueOf() { return 9; } }];
    eq("types", mixed.map(x => typeof x === "bigint" ? "b" : x + 1), [2, 3.5, "31", 1, null, 2, "b", 10]);
    for (const at of [0, 30, 59]) {
        let n = 0;
        try {
            list.forEach(e => { n++; if (e.n === at) throw Error("at " + at); });
            throw Error("it did not throw");
        } catch (e) {
            eq("throw", [e.message, n], ["at " + at, at + 1]);
        }
    }
    let gets = 0;
    const o = { get g() { gets++; return gets; } };
    eq("getter", [1, 2, 3].map(() => o.g), [1, 2, 3]);
    // the list changing under it
    let a = [1, 2, 3, 4, 5, 6];
    eq("shrinks", a.map(x => { if (x === 2) a.length = 4; return x; }).length, 6);
    a = [1, 2, 3];
    a.forEach(x => { if (a.length < 9) a.push(x); });
    eq("grows", a.length, 6);
    a = [1, 2, , 4];
    eq("holes", [a.filter(() => true).length, 2 in a.map(x => x)], [3, false]);
    a = [3, 1, 2];
    eq("made slow", a.filter(x => { if (x === 3) a[1000] = 1; return true; }).length, 3);
    // sorting
    const u = [5, undefined, 3, , 1, undefined, 4];
    u.sort((x, y) => x - y);
    eq("undefined and holes", [u.length, 6 in u, 5 in u, u.slice(0, 4)], [7, false, true, [1, 3, 4, 5]]);
    eq("sort", [...list].sort((x, y) => y.n - x.n)[0].n, 59);
    eq("sort stable", [...list].sort((x, y) => x.s < y.s ? -1 : x.s > y.s ? 1 : 0).slice(0, 3).map(e => e.n), [0, 7, 14]);
    a = [3, 2, 1];
    a.sort((x, y) => { a.length = 0; return x - y; });
    eq("sort of one emptied", a, [1, 2, 3]);
    a = [3, 2, 1];
    try { a.sort(() => { throw Error("no"); }); } catch (e) { eq("sort throws", [e.message, a], ["no", [3, 2, 1]]); }
    eq("sort by text", [10, 9, 1, "b", "a"].sort(), [1, 10, 9, "a", "b"]);
    const frozen = Object.freeze([2, 1]);
    try { frozen.sort((x, y) => x - y); throw Error("sorted"); } catch (e) { eq("frozen", e instanceof TypeError, true); }
    const shut = Object.preventExtensions([2, 1]);
    eq("not extensible", shut.sort((x, y) => x - y), [1, 2]);
    // lists put together
    eq("spread", [0, ...[1, 2], ..."ab", ...new Set([5]), ...[], 7, ...[8, 9]], [0, 1, 2, "a", "b", 5, 7, 8, 9]);
    const s = [...[1, 2], ...[3]];
    s.push(4);
    eq("spread, then pushed on", [s.length, s], [4, [1, 2, 3, 4]]);
    eq("spread of holes", 1 in [...[1, , 3]], true);
    // numbers asked about
    eq("isFinite", [1, 1.5, NaN, Infinity, "1", null].map(x => Number.isFinite(x)), [true, true, false, false, false, false]);
    eq("Number", [1, 1.5, "2", null, true, ""].map(x => Number(x)), [1, 1.5, 2, 0, 1, 0]);
    // against null, of what is read and of what is made
    eq("== null", [0, "", null, undefined, false, NaN, {}, "x"].map(x => [x][0] == null), [false, false, true, true, false, false, false, false]);
    eq("null !=", [0, null, undefined, {}].map(x => null != [x][0]), [true, false, false, true]);
    eq("made", [1, 2].map(x => ({ x }) == null || "a" + x == null), [false, false]);
    // the literal first, as minifiers write it, against every kind of value
    const kinds = [0, 1.5, "", "x", "xy".slice(0, 1), null, undefined, true, false, NaN, 1, {}, 5n, "a".concat(turn)];
    const say = f => kinds.map(v => f([v][0]) ? 1 : 0).join("");
    eq("null ==", say(v => null == v), "00000110000000");
    eq("null !==", say(v => null !== v), "11111011111111");
    eq("undefined ===", say(v => void 0 === v), "00000010000000");
    eq("'' ===", say(v => "" === v), "00100000000000");
    eq("'x' ===", say(v => "x" === v), "00011000000000");
    eq("'x' !==", say(v => "x" !== v), "11100111111111");
    eq("'' ==", say(v => "" == v), "10100000100000");
    eq("true ===", say(v => true === v), "00000001000000");
    eq("false ==", say(v => !1 == v), "10100000100000");
    eq("1 ===", say(v => 1 === v), "00000000001000");
    eq("1 ==", say(v => 1 == v), "00000001001000");
    eq("chained", say(v => null == v === true), "00000110000000");
    eq("typeof", say(v => "string" === typeof v), "00111000000001");
    let order = "";
    const at = (n, v) => { order += n; return v; };
    eq("order", [null == at("a", null) != at("b", 1), 2 === (at("c"), at("d", 2)), order], [false, true, "abcd"]);
}
for (let turn = 0; turn < 40; turn++) round(turn);
globalThis.callbacksDone = true;
