# Turn the port toolkit's decompiled RSX programs (HLSL text from fpdec.exe / vpdec.exe) into Godot shading
# language. Only the forms those two decompilers write are handled; anything else raises ConvError.
#
#   fp_body(hlsl)  -> list of Godot statements for fragment(), the texture units used, the output registers
#   vp_body(hlsl)  -> list of Godot statements for vertex(), the constant registers used, the outputs written
#
# Type rules: every register is a vec4; a swizzle of n letters has width n; dot() and a 1-letter swizzle are
# floats; HLSL's implicit scalar-to-vector widening is written out where GLSL needs it (comparisons, ternaries).
import re


class ConvError(Exception):
    pass


TOKEN = re.compile(r"\s*(?:(\d+\.\d*(?:[eE][-+]?\d+)?|\d+(?:[eE][-+]?\d+)?|\.\d+(?:[eE][-+]?\d+)?)|([A-Za-z_][A-Za-z_0-9]*)|(>=|<=|==|!=|&&|\|\||[-+*/(),.?:<>!\[\]]))")


def tokenize(s):
    out, p = [], 0
    s = s.rstrip()
    while p < len(s):
        m = TOKEN.match(s, p)
        if not m or m.end() == p:
            raise ConvError("cannot read: " + s[p:p + 40])
        num, ident, op = m.groups()
        out.append(("num", num) if num else ("id", ident) if ident else ("op", op))
        p = m.end()
    return out


class Node:
    def __init__(self, text, width):
        self.text, self.width = text, width  # width 1 = float, 2..4 = vecN, 0 = bool scalar, -4 = bvec4


def vec(w):
    return "float" if w == 1 else "vec%d" % w


def widen(n, w):
    """n as a value of width w (scalar broadcast)."""
    if n.width == w or w == 1:
        return n.text
    if n.width == 1:
        return "%s(%s)" % (vec(w), n.text)
    if n.width > w:
        return "(%s).%s" % (n.text, "xyzw"[:w])
    return "%s(%s%s)" % (vec(w), n.text, ", 0.0" * (w - n.width))


class Parser:
    def __init__(self, toks, ctx):
        self.t, self.i, self.ctx = toks, 0, ctx

    def peek(self, k=0):
        return self.t[self.i + k] if self.i + k < len(self.t) else ("end", "")

    def take(self, val=None):
        tok = self.peek()
        if val is not None and tok[1] != val:
            raise ConvError("expected %s, got %s" % (val, tok[1]))
        self.i += 1
        return tok

    def expr(self):
        c = self.compare()
        if self.peek()[1] == "?":
            self.take("?")
            a = self.expr()
            self.take(":")
            b = self.expr()
            w = max(a.width, b.width, 1)
            if c.width == 0:
                return Node("((%s) ? (%s) : (%s))" % (c.text, widen(a, w), widen(b, w)), w)
            # componentwise select: c is a vec4 of 0/1 made by a comparison
            cw = widen(Node(c.text, abs(c.width)), w)
            return Node("mix(%s, %s, %s)" % (widen(b, w), widen(a, w), cw), w)
        return c

    def compare(self):
        a = self.additive()
        op = self.peek()[1]
        if op in (">", ">=", "<", "<=", "==", "!="):
            self.take()
            b = self.additive()
            w = max(a.width, b.width)
            if w == 1:
                return Node("(%s %s %s)" % (a.text, op, b.text), 0)
            fn = {">": "greaterThan", ">=": "greaterThanEqual", "<": "lessThan", "<=": "lessThanEqual",
                  "==": "equal", "!=": "notEqual"}[op]
            return Node("%s(%s(%s, %s))" % (vec(w), fn, widen(a, w), widen(b, w)), -w)
        return a

    def additive(self):
        a = self.term()
        while self.peek()[1] in ("+", "-"):
            op = self.take()[1]
            b = self.term()
            w = max(a.width, b.width)
            a = Node("(%s %s %s)" % (widen(a, w), op, widen(b, w)), w)
        return a

    def term(self):
        a = self.unary()
        while self.peek()[1] in ("*", "/"):
            op = self.take()[1]
            b = self.unary()
            w = max(a.width, b.width)
            a = Node("(%s %s %s)" % (widen(a, w), op, widen(b, w)), w)
        return a

    def unary(self):
        if self.peek()[1] == "-":
            self.take()
            a = self.unary()
            return Node("(-%s)" % a.text, a.width)
        if self.peek()[1] == "!":
            self.take()
            a = self.unary()
            return Node("(!%s)" % a.text, a.width)
        return self.postfix()

    def postfix(self):
        a = self.primary()
        while True:
            tok = self.peek()
            if tok[1] == ".":
                self.take()
                name = self.take()[1]
                if name == "Sample" or name == "SampleLevel":
                    raise ConvError("Sample on a non-texture")
                if not re.fullmatch(r"[xyzw]{1,4}", name):
                    raise ConvError("member " + name)
                a = Node("%s.%s" % (a.text, name), len(name) if a.width != 1 else len(name))
                if a.width == 1 and len(name) > 1:
                    a = Node("%s(%s)" % (vec(len(name)), a.text.rsplit(".", 1)[0]), len(name))
            elif tok[1] == "[":
                self.take()
                idx = self.expr()
                self.take("]")
                it = idx.text[:-2] if re.fullmatch(r"\d+\.0", idx.text) else idx.text
                a = Node("%s[%s]" % (a.text, it), 4)
            else:
                return a

    def args(self):
        self.take("(")
        out = []
        if self.peek()[1] != ")":
            out.append(self.expr())
            while self.peek()[1] == ",":
                self.take()
                out.append(self.expr())
        self.take(")")
        return out

    def primary(self):
        kind, val = self.peek()
        if kind == "num":
            self.take()
            v = val if any(c in val for c in ".eE") else val + ".0"
            if v.startswith("."):
                v = "0" + v
            return Node(v, 1)
        if val == "(":
            # cast (float4)X or parenthesis
            if self.peek(1)[1] in ("float4", "float", "int4") and self.peek(2)[1] == ")":
                self.take("(")
                t = self.take()[1]
                self.take(")")
                a = self.unary()
                if t == "float":
                    return Node("float(%s)" % widen(a, 1), 1)
                if a.width < 0:
                    return Node(a.text, 4)          # comparison result is already a vec4 of 0/1
                return Node(widen(a, 4) if a.width != 4 else a.text, 4)
            self.take("(")
            a = self.expr()
            self.take(")")
            return Node("(%s)" % a.text, a.width)
        if kind == "id":
            self.take()
            return self.ident(val)
        raise ConvError("unexpected " + val)

    def ident(self, name):
        ctx = self.ctx
        if name in ("float4", "float3", "float2"):
            w = int(name[-1])
            args = self.args()
            parts = [a.text for a in args]
            if len(args) == 1 and args[0].width == 1:
                return Node("vec%d(%s)" % (w, parts[0]), w)
            return Node("vec%d(%s)" % (w, ", ".join(parts)), w)
        if name == "rsx_tex":
            self.take("[")
            unit = int(self.take()[1])
            self.take("]")
            self.take(".")
            meth = self.take()[1]
            args = self.args()
            ctx.setdefault("units", set()).add(unit)
            uv = args[1]
            uvt = widen(uv, 2) if uv.width >= 2 else "vec2(%s)" % uv.text
            if meth == "Sample":
                return Node("texture(tex%d, %s)" % (unit, uvt), 4)
            if meth == "SampleLevel":
                return Node("textureLod(tex%d, %s, %s)" % (unit, uvt, args[2].text), 4)
            raise ConvError("texture method " + meth)
        if name == "rsx_samp":
            self.take("[")
            self.take()
            self.take("]")
            return Node("0", 1)
        if name == "input":
            self.take(".")
            m = self.take()[1]
            if re.fullmatch(r"tc\d", m):
                ctx.setdefault("inputs", set()).add(m)
                return Node(m, 4)
            if m in ("col0", "col1"):
                ctx.setdefault("inputs", set()).add(m)
                return Node(m, 4)
            if m == "fog":
                return Node("vec4(0.0)", 4)
            if m == "_rsx_front":
                return Node("FRONT_FACING", 0)
            if m == "position":
                return Node("FRAGCOORD", 4)
            if re.fullmatch(r"a\d+", m):
                return Node(m, 4)
            raise ConvError("input." + m)
        if name == "_rsx_inv_w":
            self.args()
            return Node("FRAGCOORD.w", 1)
        if name == "_rsx_wpos":
            a = self.args()[0]
            return Node(a.text, 4)
        if name in ("abs", "sqrt", "saturate", "exp2", "log2", "rsqrt", "frac", "floor", "ceil", "sign", "sin", "cos",
                    "normalize", "ddx", "ddy"):
            a = self.args()[0]
            fn = {"saturate": "clamp", "rsqrt": "inversesqrt", "frac": "fract", "ddx": "dFdx", "ddy": "dFdy"}.get(name, name)
            if name == "saturate":
                return Node("clamp(%s, 0.0, 1.0)" % a.text, a.width)
            return Node("%s(%s)" % (fn, a.text), a.width)
        if name in ("max", "min", "pow", "step"):
            a, b = self.args()
            w = max(a.width, b.width)
            return Node("%s(%s, %s)" % (name, widen(a, w), widen(b, w)), w)
        if name in ("lerp",):
            a, b, c = self.args()
            w = max(a.width, b.width)
            return Node("mix(%s, %s, %s)" % (widen(a, w), widen(b, w), widen(c, w) if c.width != 1 else c.text), w)
        if name == "clamp":
            a, b, c = self.args()
            w = a.width
            return Node("clamp(%s, %s, %s)" % (a.text, widen(b, w) if b.width != 1 else b.text,
                                               widen(c, w) if c.width != 1 else c.text), w)
        if name == "dot":
            a, b = self.args()
            w = min(max(a.width, 1), max(b.width, 1))
            if w == 1:
                return Node("(%s * %s)" % (a.text, b.text), 1)
            return Node("dot(%s, %s)" % (widen(a, w), widen(b, w)), 1)
        if name in ("vp_mul", "vp_dot3", "vp_dot4", "vp_mul1"):
            args = self.args()
            w = 1 if name != "vp_mul" else 4
            return Node("%s(%s)" % (name, ", ".join(widen(x, 4) if name != "vp_mul1" else x.text for x in args)), w)
        if name == "vp_c":
            self.take("[")
            idx = self.expr()
            self.take("]")
            try:
                ctx.setdefault("consts", set()).add(int(float(idx.text)))
                idx = Node(str(int(float(idx.text))), 1)
                return Node("vp_c%d" % int(float(idx.text)), 4)
            except ValueError:
                raise ConvError("indexed vertex constant")
        if name in ("r", "h", "v", "o", "cc", "cc0", "cc1", "_v", "_p", "_o", "fp_constants"):
            return Node(name, 4)
        if name in ("true", "false"):
            return Node(name, 0)
        raise ConvError("name " + name)


def convert_expr(text, ctx):
    p = Parser(tokenize(text), ctx)
    n = p.expr()
    if p.peek()[0] != "end":
        raise ConvError("left over: %s" % (p.t[p.i:p.i + 5],))
    return n


ASSIGN = re.compile(r"^\s*(float4\s+)?([A-Za-z_][A-Za-z0-9_]*(?:\[\d+\])?(?:\.[xyzw]{1,4})?)\s*=\s*(.*)$")


def convert_statement(stmt, ctx):
    stmt = stmt.strip()
    if not stmt:
        return None
    m = ASSIGN.match(stmt)
    if not m:
        raise ConvError("statement: " + stmt[:60])
    decl, lhs, rhs = m.groups()
    n = convert_expr(rhs, ctx)
    w = len(lhs.rsplit(".", 1)[1]) if "." in lhs else 4
    if n.width < 0:
        n = Node(n.text, 4)
    if n.width == 0:
        n = Node("float(%s)" % n.text, 1)
    return "%s = %s;" % (lhs, widen(n, w))


def statements(body):
    """Split a decompiled main() body into simple statements (blocks and braces flattened)."""
    out = []
    for line in body.splitlines():
        s = line.strip()
        if not s or s.startswith("//") or s.startswith("#") or s.startswith("[unroll]"):
            continue
        s = s.replace("{", ";").replace("}", ";")
        for part in s.split(";"):
            part = part.strip()
            if part:
                out.append(part)
    return out


def fp_body(hlsl):
    """Fragment program -> (statements, ctx). ctx: units, inputs, outputs {target: register}."""
    ctx = {}
    m = re.search(r"\n(?:PSOutput|float4) main\(PSInput input\)[^{]*\{\n(.*)\n\}", hlsl, re.S)
    if not m:
        raise ConvError("no fragment main")
    body = m.group(1)
    outs = {}
    for t, reg in re.findall(r"float4 _o(\d) = (r\[\d+\]|h\[\d+\]);", body):
        outs[int(t)] = reg
    single = re.search(r"float4 _o = (r\[\d+\]|h\[\d+\]);", body)
    if single:
        outs[0] = single.group(1)
    body = body.split("PSOutput _out;")[0].split("float4 _o =")[0]
    lines = []
    for st in statements(body):
        if st.startswith("float4 r[") or st.startswith("float4 h[") or st.startswith("float4 cc0") or st.startswith("for (") or st.startswith("float4 cc1"):
            continue
        if re.fullmatch(r"r\[_i\] = \(float4\)0|h\[_i\] = \(float4\)0", st):
            continue
        lines.append(convert_statement(st, ctx))
    ctx["outputs"] = outs
    return lines, ctx


def vp_body(hlsl):
    ctx = {}
    m = re.search(r"VSOutput main\(VSInput input\) \{\n(.*)\n\s*VSOutput Out;", hlsl, re.S)
    if not m:
        raise ConvError("no vertex main")
    lines = []
    for st in statements(m.group(1)):
        if re.match(r"(float4 v\[16\]|v\[\d+\]=input|float4 r\[32\]|int4 a0|float4 cc\[2\]|cc\[\d\] =|for \(|r\[_i\]=|o\[_j\]=)", st):
            continue
        if st.startswith("int4") or st.startswith("float4 r") or st.startswith("float4 o"):
            continue
        lines.append(convert_statement(st, ctx))
    tail = hlsl[m.end():]
    ctx["outputs"] = dict(re.findall(r"Out\.(t\d|col[01])\s*=\s*(o\[\d+\])", tail))
    return lines, ctx
