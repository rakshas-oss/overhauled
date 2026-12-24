using System;
using System.Runtime.InteropServices;

namespace Rakshas.Overhauled
{
    public static class MathFabric
    {
        public const int MaxElements = 65536;
        private const string Library = "overhauled_unity";

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern uint oh_unity_abi_version();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern uint oh_unity_dot([In, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 2)] double[] lhs,
            [In, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 2)] double[] rhs, uint count, out double result);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern uint oh_unity_add([In, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 3)] double[] lhs,
            [In, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 3)] double[] rhs,
            [Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 3)] double[] result, uint count);

        private static uint Check(double[] lhs, double[] rhs)
        {
            if (lhs == null || rhs == null || lhs.Length != rhs.Length ||
                lhs.Length == 0 || lhs.Length > MaxElements)
                throw new ArgumentException("Expected equal vectors of 1..65536 elements.");
            ValidateNativeAbi();
            return (uint)lhs.Length;
        }

        internal static void ValidateNativeAbi()
        {
#if !(UNITY_STANDALONE_WIN || UNITY_STANDALONE_LINUX || UNITY_STANDALONE_OSX || UNITY_EDITOR)
            throw new PlatformNotSupportedException("Native desktop bridge required.");
#else
            if (oh_unity_abi_version() != 1)
                throw new InvalidOperationException("Unsupported Overhauled Unity ABI.");
#endif
        }

        private static void RequireSuccess(uint status)
        {
            if (status != 0) throw new InvalidOperationException("Math Fabric status " + status);
        }

        public static double Dot(double[] lhs, double[] rhs)
        {
            uint count = Check(lhs, rhs);
            RequireSuccess(oh_unity_dot(lhs, rhs, count, out double value));
            return value;
        }

        // Output must be caller-owned and distinct, avoiding marshaller-dependent aliasing.
        public static void Add(double[] lhs, double[] rhs, double[] output)
        {
            if (output == null || lhs == null || output.Length != lhs.Length ||
                ReferenceEquals(lhs, output) || ReferenceEquals(rhs, output))
                throw new ArgumentException("Expected distinct output of matching length.");
            uint count = Check(lhs, rhs);
            RequireSuccess(oh_unity_add(lhs, rhs, output, count));
        }
    }
}
