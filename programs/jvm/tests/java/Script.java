import javax.script.*;
import java.util.*;

// JavaScript, run by Nashorn: thousands of call sites with bootstrap methods of its own.
public class Script {
    public interface Shape { double area(double k); }
    public static void main(String[] args) throws Exception {
        ScriptEngine js = new ScriptEngineManager().getEngineByName("nashorn");
        js.eval(String.join("\n",
            "var f = function(n) { return n < 2 ? n : f(n-1) + f(n-2); };",
            "print('fib ' + f(12));",
            "var o = {a: 1, b: [1,2,3]}; o.b.push(4); print(JSON.stringify(o));",
            "var L = Java.type('java.util.ArrayList'); var l = new L(); l.add('x'); l.add(5); print(l + ' ' + l.size());",
            "print([3,1,2].sort().map(function(x) { return x * 2; }).join());",
            "print('a1b22c'.replace(/[0-9]+/g, function(d) { return '<' + d + '>'; }) + ' ' + /(\\w)(\\d)/.exec('--k7')[2]);",
            "try { null.x; } catch (e) { print(e instanceof TypeError, e.message); }",
            "try { l.get(9); } catch (e) { print(e.getClass().getName()); } finally { print('finally'); }",
            "function counter() { var n = 0; return function() { return ++n; }; }",
            "var c = counter(), d = counter(); c(); c(); print(c(), d());",
            "function P(x) { this.x = x; } P.prototype.twice = function() { return this.x * 2; }; print(new P(21).twice());",
            "var t = 0; for (var i = 0; i < 300; ++i) { t += i % 7 ? i : 0.5; } print(t);",
            "var shape = new (Java.type('Script.Shape'))(function(k) { return k * k; });"));
        System.out.println(((Shape) js.get("shape")).area(3));
        js.put("list", Arrays.asList(1, 2, 3));
        System.out.println(js.eval("var s = 0; for each (var v in list) s += v; s"));
        System.out.println(((Invocable) js).invokeFunction("f", 10));
        try { js.eval("var x = ;"); } catch (ScriptException e) { System.out.println(e.getMessage()); }
        try { js.eval("throw new Error('own')"); } catch (ScriptException e) { System.out.println(e.getMessage()); }
    }
}
