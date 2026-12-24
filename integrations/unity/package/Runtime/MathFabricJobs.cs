using System;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;

namespace Rakshas.Overhauled
{
    /// <summary>Bounded CPU reference work on Unity's job workers.</summary>
    public static class MathFabricJobs
    {
        [DllImport("overhauled_unity", CallingConvention = CallingConvention.Cdecl)]
        private static extern uint oh_unity_add(IntPtr lhs, IntPtr rhs, IntPtr output, uint count);
        [DllImport("overhauled_unity", CallingConvention = CallingConvention.Cdecl)]
        private static extern uint oh_unity_dot(IntPtr lhs, IntPtr rhs, uint count, IntPtr output);

        private static void Validate(NativeArray<double> lhs, NativeArray<double> rhs,
            NativeArray<double> output, NativeArray<uint> status, int outputLength)
        {
            if (!lhs.IsCreated || !rhs.IsCreated || !output.IsCreated || !status.IsCreated ||
                lhs.Length < 1 || lhs.Length > MathFabric.MaxElements || rhs.Length != lhs.Length ||
                output.Length != outputLength || status.Length != 1)
                throw new ArgumentException("Invalid native job buffer lengths.");
            MathFabric.ValidateNativeAbi();
        }

        // All buffers are caller-owned. Keep them allocated until the handle
        // completes; read the status before consuming the output.
        public static JobHandle ScheduleAdd(NativeArray<double> lhs, NativeArray<double> rhs,
            NativeArray<double> output, NativeArray<uint> status, JobHandle dependency = default)
        {
            Validate(lhs, rhs, output, status, lhs.Length);
            return new AddJob { Lhs = lhs, Rhs = rhs, Output = output, Status = status }
                .Schedule(dependency);
        }

        public static JobHandle ScheduleDot(NativeArray<double> lhs, NativeArray<double> rhs,
            NativeArray<double> output, NativeArray<uint> status, JobHandle dependency = default)
        {
            Validate(lhs, rhs, output, status, 1);
            return new DotJob { Lhs = lhs, Rhs = rhs, Output = output, Status = status }
                .Schedule(dependency);
        }

        // Do not Burst-compile these jobs. Retain normal NativeArray safety
        // checks; the native entry point validates overlap and numeric inputs.
        private struct AddJob : IJob
        {
            [ReadOnly] public NativeArray<double> Lhs;
            [ReadOnly] public NativeArray<double> Rhs;
            [WriteOnly] public NativeArray<double> Output;
            [WriteOnly] public NativeArray<uint> Status;

            public unsafe void Execute()
            {
                Status[0] = oh_unity_add(
                    (IntPtr)NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(Lhs),
                    (IntPtr)NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(Rhs),
                    (IntPtr)NativeArrayUnsafeUtility.GetUnsafePtr(Output), (uint)Lhs.Length);
            }
        }

        private struct DotJob : IJob
        {
            [ReadOnly] public NativeArray<double> Lhs;
            [ReadOnly] public NativeArray<double> Rhs;
            [WriteOnly] public NativeArray<double> Output;
            [WriteOnly] public NativeArray<uint> Status;

            public unsafe void Execute()
            {
                Status[0] = oh_unity_dot(
                    (IntPtr)NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(Lhs),
                    (IntPtr)NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(Rhs),
                    (uint)Lhs.Length, (IntPtr)NativeArrayUnsafeUtility.GetUnsafePtr(Output));
            }
        }
    }
}
