using System.Diagnostics.CodeAnalysis;
using System.Globalization;

namespace OpenMason.Bindgen;

/// <summary>C's constant expressions: long, float, double, or one string.</summary>
internal sealed class Expression
{
    private static readonly string[][] Levels = [["|"], ["^"], ["&"], ["<<", ">>"], ["+", "-"], ["*", "/", "%"]];

    private readonly List<string> tokens;
    private readonly Dictionary<string, object> known;
    private int at;

    private Expression(List<string> tokens, Dictionary<string, object> known) => (this.tokens, this.known) = (tokens, known);

    private sealed class NoConstant : Exception;

    public static bool TryEvaluate(List<string> tokens, Dictionary<string, object> known, [NotNullWhen(true)] out object? value)
    {
        value = null;
        if (tokens.Count == 1 && tokens[0].StartsWith('"')) value = tokens[0][1..^1];
        else
        {
            var e = new Expression(tokens, known);
            try
            {
                object of = e.Binary(0);
                if (e.at == tokens.Count) value = of;
            }
            catch (NoConstant)
            {
            }
        }
        return value != null;
    }

    private object Binary(int level)
    {
        if (level == Levels.Length) return Unary();
        object left = Binary(level + 1);
        while (at < tokens.Count && Levels[level].Contains(tokens[at])) left = Apply(tokens[at++], left, Binary(level + 1));
        return left;
    }

    private static object Apply(string op, object a, object b)
    {
        if (a is long x && b is long y)
        {
            return op switch
            {
                "|" => x | y, "^" => x ^ y, "&" => x & y, "<<" => x << (int)y, ">>" => x >> (int)y, "+" => x + y, "-" => x - y, "*" => x * y,
                _ when y == 0 => throw new NoConstant(),
                "/" => x / y,
                _ => x % y,
            };
        }
        if (a is string || b is string) throw new NoConstant();
        double p = Convert.ToDouble(a, CultureInfo.InvariantCulture), q = Convert.ToDouble(b, CultureInfo.InvariantCulture);
        double r = op switch { "+" => p + q, "-" => p - q, "*" => p * q, "/" => p / q, _ => throw new NoConstant() };
        return a is double || b is double ? r : (object)(float)r;
    }

    private object Unary()
    {
        if (at >= tokens.Count) throw new NoConstant();
        string t = tokens[at++];
        switch (t)
        {
            case "-": return Unary() switch { long l => (object)-l, float f => -f, double d => -d, _ => throw new NoConstant() };
            case "+": return Unary();
            case "~": return Unary() is long bits ? ~bits : throw new NoConstant();
            case "(":
                object inside = Binary(0);
                return at < tokens.Count && tokens[at++] == ")" ? inside : throw new NoConstant();
            default:
                return char.IsDigit(t[0]) || t[0] == '.' ? Number(t) : known.TryGetValue(t, out object? v) ? v : throw new NoConstant();
        }
    }

    private static object Number(string t)
    {
        bool hex = t.StartsWith("0x", StringComparison.OrdinalIgnoreCase);
        if (!hex && t.AsSpan().IndexOfAny('.', 'e', 'E') >= 0)
        {
            return t[^1] is 'f' or 'F' ? (object)float.Parse(t[..^1], CultureInfo.InvariantCulture) : double.Parse(t, CultureInfo.InvariantCulture);
        }
        string digits = t.TrimEnd('u', 'U', 'l', 'L');
        if (!hex && digits.Length > 1 && digits[0] == '0') throw new NoConstant(); // octal: none of ours
        return (long)(hex ? Convert.ToUInt64(digits[2..], 16) : ulong.Parse(digits, CultureInfo.InvariantCulture));
    }
}
