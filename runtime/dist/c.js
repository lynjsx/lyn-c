/*! lyn-c | MIT | What markup means in the browser, for code made by src/lyn_component.c.
 * src/lyn_ops.c works out the same markup on the server: change both. */
(function (g) {
  "use strict";
  function nul(v) { return v === undefined || v === null; }
  function php() { return g.__pe && g.__pe.php; }
  function raw(v) { return v; }

  function x(v) { /* between tags */
    if (nul(v) || typeof v === "boolean") return "";
    if (Array.isArray(v)) return v.map(x).join("");
    return String(v);
  }
  function a(v) { /* in an attribute */
    return nul(v) || v === false ? null : v === true ? true : String(v);
  }
  function t(v) { return v === undefined ? "undefined" : String(v); } /* in `text ${v}` */

  function units(v) { return typeof v === "string" ? v.length : 0; }
  function truthy(v) {
    if (nul(v) || v === false || v === 0 || v !== v || v === "" || v === "0" || v === "false") return false;
    return typeof v !== "object" || (Array.isArray(v) ? v.length : keys(v).length) > 0;
  }
  function int(v) {
    if (typeof v === "boolean") return v ? 1 : 0;
    if (typeof v === "number") return Math.trunc(v) || 0;
    var m = typeof v === "string" && /^\s*([+-]?\d+)/.exec(v);
    return m ? Number(m[1]) : 0;
  }
  function dbl(v) {
    if (typeof v === "boolean") return v ? 1 : 0;
    if (typeof v === "number") return v;
    var n = typeof v === "string" ? parseFloat(v) : 0;
    return n !== n ? 0 : n;
  }
  function as(type, v, other) { /* lyn_as_int(v, other) and (int)v of C */
    switch (type) {
      case "str": return typeof v === "string" ? v : other;
      case "int": return nul(v) ? other : int(v);
      case "double": return nul(v) ? other : dbl(v);
      case "bool": return nul(v) ? other : truthy(v);
      case "trunc": return Math.trunc(Number(v));
      case "units": return units(v);
      case "first": return typeof v === "string" ? v.charAt(0) : "";
      default: return !!v;
    }
  }

  function keys(o) {
    if (Array.isArray(o)) return Object.keys(o);
    var p = php();
    return o && typeof o === "object" ? (p && p.ownKeys ? p.ownKeys(o) : Object.keys(o)) : [];
  }
  function values(o) { return keys(o).map(function (k) { return o[k]; }); }
  function entries(o) { return keys(o).map(function (k) { return [k, o[k]]; }); }
  function sort(l, f) { return Array.isArray(l) ? l.slice().sort(f) : undefined; }
  function reverse(l) { return Array.isArray(l) ? l.slice().reverse() : undefined; }

  function fmtMoney(v, sign) {
    var n = Number(v);
    if (!isFinite(n)) n = 0;
    var s = Math.abs(n).toFixed(2), neg = n < 0 && /[1-9]/.test(s), dot = s.indexOf(".");
    return (neg ? "-" : "") + (sign === undefined ? "$" : String(sign)) + s.slice(0, dot).replace(/\B(?=(\d{3})+$)/g, ",") + s.slice(dot);
  }
  function fmtPhp(v) { return fmtMoney(v, "\u20b1"); }

  var defs = Object.create(null);
  var lyn = g.__lyn;
  if (lyn && !lyn.__c) { /* remembers each component, for vary() */
    var reg = lyn.register;
    lyn.__c = true;
    lyn.register = function (name, def) { defs[name] = def; return reg.call(lyn, name, def); };
  }
  /* the same component in a page that has no use for some of its contexts */
  function vary(name, as_, without) {
    var d = defs[name];
    if (!d) return;
    var c = {};
    without = without.split(",");
    Object.keys(d.context || {}).forEach(function (k) { if (without.indexOf(k) < 0) c[k] = d.context[k]; });
    g.__lyn.register(as_, Object.assign({}, d, { context: Object.keys(c).length ? c : undefined }));
  }

  g.__lc = {
    x: x, a: a, t: t, as: as, raw: raw, sort: sort, reverse: reverse, keys: keys, values: values, entries: entries, fmtMoney: fmtMoney, fmtPhp: fmtPhp, vary: vary,
    title: function (v) { document.title = x(v); },
    redirect: function (u) { g.__lyn.navigate(String(u)); }
  };
})(typeof window !== "undefined" ? window : globalThis);
