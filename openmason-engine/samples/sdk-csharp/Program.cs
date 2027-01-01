// A C# program that has only Open Mason's SDK: it calls the settings store (mst_*) and the lights (mlt_*) through the generated
// bindings, and checks that a call allocates nothing.
//
//   Consumer <folder of the native libraries>

using System.Diagnostics;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using OpenMason.Native;
using static OpenMason.Native.LightsAbi;
using static OpenMason.Native.SettingsAbi;

internal static unsafe class Consumer
{
    private static int Main(string[] args)
    {
        if (args.Length != 1)
        {
            Console.Error.WriteLine("Consumer <folder of the native libraries>");
            return 2;
        }
        try
        {
            Missing();
            NativeLibraries.Folder = args[0];
            int functions = EveryFunction();
            Settings();
            Lights();
            CallsAllocateNothing();
            Console.WriteLine($"C#: {functions} functions found, settings and lights right, no garbage");
            return 0;
        }
        catch (Exception e)
        {
            Console.Error.WriteLine($"Consumer: {e.Message}\n{e.StackTrace}");
            return 1;
        }
    }

    private static void Expect(bool good, [CallerArgumentExpression(nameof(good))] string what = "")
    {
        if (!good) throw new InvalidOperationException("not so: " + what);
    }

    // What a program hears that calls a library it does not have, or an API of another version.
    private static void Missing()
    {
        NativeApi none = NativeApi.Open("game/none.h", "no_such_library", "none_abi_version", 1);
        Expect(!none.Available && none.Failure!.StartsWith("game/none.h: "));
        try
        {
            none.Function("none");
            Expect(false, "a call without a library throws");
        }
        catch (InvalidOperationException e)
        {
            Expect(e.Message == none.Failure);
        }
    }

    // Every function of every header is in its library, and every version is the header's.
    private static int EveryFunction()
    {
        NativeApi other = NativeApi.Open("mason/settings.h", "cenda_kernels", "mst_abi_version", 999);
        Expect(other.Failure == $"mason/settings.h: cenda_kernels has version {MST_ABI_VERSION} of it, this program was built for 999");
        int count = 0;
        foreach (Type type in typeof(NativeApi).Assembly.GetTypes().Where(t => t.Name.EndsWith("Abi") && t.IsClass))
        {
            if (type.GetNestedType("Calls", BindingFlags.NonPublic) is not { } calls) continue;
            RuntimeHelpers.RunClassConstructor(calls.TypeHandle);
            count += calls.GetFields(BindingFlags.Static | BindingFlags.NonPublic).Length;
        }
        Expect(count > 1500);
        return count;
    }

    private static void Settings()
    {
        SettingsAbi.Api.Require();
        mst_store* store = mst_create();
        fixed (byte* name = "volume"u8, key = "tone"u8, first = "aces"u8, second = "agx"u8, path = "nowhere/none.json"u8)
        {
            var volume = new mst_setting { name = name, type = MST_FLOAT, min = 0, max = 1, number = 0.5 };
            Expect(mst_add(store, &volume) == 0);
            byte** choices = stackalloc byte*[] { first, second };
            var tone = new mst_setting { name = key, type = MST_TEXT, text = first, choices = choices, choice_count = 2 };
            Expect(mst_add(store, &tone) == 1);

            Expect(mst_set_number(store, 0, 3) == (MST_CHANGED | MST_ADJUSTED));
            Expect(mst_number(store, 0) == 1);
            Expect(mst_set_text(store, 1, second) == MST_CHANGED);
            Expect(NativeApi.Text(mst_text(store, 1)) == "agx");
            Expect(mst_load(store, path) == MST_ERR_MISSING);
            Expect(NativeApi.Text(mst_write(store))!.Contains("\"tone\""));
            int* changed = stackalloc int[2];
            Expect(mst_changed(store, 0, changed, 2) == 2 && changed[1] == 1);
        }
        mst_destroy(store);
    }

    private static void Lights()
    {
        LightsAbi.Api.Require();
        Expect(MathF.Abs(mlt_light_pulse(0.5f, 1) - 1) < 1e-6f);
        mlt_select_settings settings;
        Expect(mlt_select_settings_default(&settings) == MLT_OK && settings.near_capacity == MLT_MAX_NEAR);

        // Three lights, the nearest last.
        mlt_candidate* lights = stackalloc mlt_candidate[3];
        for (int i = 0; i < 3; i++) lights[i].position[0] = 30 - 10 * i;
        double* eye = stackalloc double[3] { 0, 0, 0 };
        mlt_selection* chosen = stackalloc mlt_selection[3];
        int count;
        Expect(mlt_select(&settings, eye, 0, lights, 3, chosen, 3, &count) == MLT_OK);
        Expect(count == 3 && chosen[0].candidate == 2 && chosen[2].candidate == 0 && chosen[0].distance_sq == 100);

        settings.far_capacity = -1;
        Expect(mlt_select(&settings, eye, 0, lights, 3, chosen, 3, &count) == MLT_ERR_ARG);
        Expect(NativeApi.Text(mlt_last_error()) != "");
    }

    private static void CallsAllocateNothing()
    {
        mst_store* store = mst_create();
        fixed (byte* name = "n"u8)
        {
            var n = new mst_setting { name = name, type = MST_INT, min = 0, max = 1e9 };
            Expect(mst_add(store, &n) == 0);
        }
        const int Calls = 2_000_000;
        Round(store, Calls); // compiled for good
        Thread.Sleep(200);
        long before = GC.GetAllocatedBytesForCurrentThread();
        long start = Stopwatch.GetTimestamp();
        double sum = Round(store, Calls);
        double ns = Stopwatch.GetElapsedTime(start).TotalNanoseconds / (3.0 * Calls);
        long garbage = GC.GetAllocatedBytesForCurrentThread() - before;
        Expect(sum > 0);
        Expect(garbage == 0, $"6,000,000 calls allocate nothing, not {garbage} bytes");
        Console.WriteLine($"C#: {ns:0.0} ns a call");
        mst_destroy(store);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static double Round(mst_store* store, int calls)
    {
        double sum = 0;
        for (int i = 0; i < calls; i++)
        {
            mst_set_number(store, 0, i);
            sum += mst_number(store, 0) + mlt_light_pulse(i, 7);
        }
        return sum;
    }
}
