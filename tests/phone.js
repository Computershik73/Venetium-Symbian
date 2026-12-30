// V8 on a phone: is it right, and how fast? (tools/build-test-sis.sh js)
function time(name, f, n) { const t = Date.now(); const r = f(n); print(name + ': ' + (Date.now() - t) + ' ms, ' + r); }
print('V8 ' + version() + ' on Symbian');
print('right: ' + [1 / 3, Math.sin(1), 0.1 + 0.2, 7 % -3, 2 ** 31 | 0, 12345678901234567890n * 98765432109876543210n, /(\d+)-(\w+)/.exec('ab 123-xyz')[2], 'ёжик'.toUpperCase(), JSON.stringify({a: [1, null, 'x']})].join(' '));
function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
time('calls (fib 27)', fib, 27);
time('integers', n => { let x = 12345, a = 0; for (let i = 0; i < n; i++) { x = Math.imul(x, 1664525) + 1013904223 | 0; a ^= x >>> 7; } return a; }, 2e7);
time('floats', n => { let s = 0; for (let i = 1; i < n; i++) s += Math.sqrt(i) * 1.0001 / i; return s.toFixed(3); }, 3e6);
time('objects', n => { let l = null, k = 0; for (let i = 0; i < n; i++) l = {i, next: i % 1000 ? l : null, s: 'a' + (i & 63)}; for (; l; l = l.next) k += l.i & 7; return k; }, 5e5);
time('strings', n => { const m = new Map(); for (let i = 0; i < n; i++) { const s = 'k' + (i * 7919 % 5003); m.set(s, (m.get(s) || 0) + 1); } return m.size; }, 2e5);
time('regular expressions', n => { let c = 0; const s = 'the quick brown fox jumps over the lazy dog 12:34:56 '.repeat(20); for (let i = 0; i < n; i++) c += s.replace(/(\w+)\s(\d+):(\d+)/g, '$3:$2 $1').length; return c; }, 300);
time('JSON', n => { const o = []; for (let i = 0; i < 2000; i++) o.push({id: i, name: 'item ' + i, tags: ['a', 'b', i % 7]}); let c = 0; for (let i = 0; i < n; i++) c += JSON.parse(JSON.stringify(o)).length; return c; }, 5);
time('sorting', n => { const a = new Float64Array(n); let x = 1; for (let i = 0; i < n; i++) a[i] = (x = x * 16807 % 2147483647); return Array.from(a).sort((p, q) => p - q)[n >> 1]; }, 1e5);
print('all right');
