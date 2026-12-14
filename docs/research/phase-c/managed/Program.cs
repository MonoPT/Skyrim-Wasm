using System.Runtime.InteropServices;

internal static class Program
{
    [DllImport("bindings", EntryPoint = "sum_range")]
    private static extern int SumRange(int first, int count);

    public static int Main()
    {
        int result = SumRange(1, 16);

        return result == 136 ? 0 : 1;
    }
}
