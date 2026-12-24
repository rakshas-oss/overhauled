using System;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;

namespace Rakshas.Overhauled
{
    public enum ResidentStatus : uint
    {
        Ok = 0, InvalidArgument = 1, SizeMismatch = 2, ShapeMismatch = 3,
        NumericOverflow = 4, Unavailable = 5, Busy = 6, Stale = 7, Limit = 8
    }

    /// <summary>
    /// Explicit local SYCL device-USM session. No Unity graphics handles are
    /// used, no backend is silently substituted. Dispose before plugin unload.
    /// </summary>
    public sealed class ResidentSimulation : IDisposable
    {
        private const string Library = "overhauled_unity";
        public const int Slots = 4;
        public const int MaxSessions = 4;
        public int Count { get; }
        private ulong session;

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern uint oh_unity_resident_abi_version();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern ResidentStatus oh_unity_resident_device_count(out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern ResidentStatus oh_unity_resident_create(int ordinal, uint count, out ulong handle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern ResidentStatus oh_unity_resident_upload(ulong handle, uint slot,
            IntPtr values, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern ResidentStatus oh_unity_resident_download(ulong handle, uint slot,
            IntPtr values, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern ResidentStatus oh_unity_resident_submit_add(ulong handle, uint lhs,
            uint rhs, uint output, out ulong ticket);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern ResidentStatus oh_unity_resident_poll(ulong handle, ulong ticket,
            out uint complete, out ResidentStatus operationStatus);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern ResidentStatus oh_unity_resident_close(ulong handle);

        private static void CheckAbi()
        {
            MathFabric.ValidateNativeAbi();
            if (oh_unity_resident_abi_version() != 1)
                throw new InvalidOperationException("Unsupported resident simulation ABI.");
        }

        private static void Require(ResidentStatus status)
        {
            if (status != ResidentStatus.Ok)
                throw new InvalidOperationException("Resident simulation status " + status);
        }

        public static ResidentStatus QueryDeviceCount(out uint count)
        {
            CheckAbi();
            return oh_unity_resident_device_count(out count);
        }

        public ResidentSimulation(int deviceOrdinal, int count)
        {
            if (deviceOrdinal < 0 || count < 1 || count > MathFabric.MaxElements)
                throw new ArgumentException("Invalid device ordinal or resident vector length.");
            CheckAbi();
            Count = count;
            Require(oh_unity_resident_create(deviceOrdinal, (uint)count, out session));
        }

        private ulong Handle()
        {
            if (session == 0) throw new ObjectDisposedException(nameof(ResidentSimulation));
            return session;
        }

        private static uint Slot(int slot)
        {
            if (slot < 0 || slot >= Slots) throw new ArgumentOutOfRangeException(nameof(slot));
            return (uint)slot;
        }

        private void CheckArray(NativeArray<double> values)
        {
            if (!values.IsCreated || values.Length != Count)
                throw new ArgumentException("NativeArray must match resident vector length.");
        }

        // Explicit synchronous transfers. Complete any Unity jobs using these
        // arrays first. The pointers do not escape the corresponding call.
        public unsafe void Upload(int slot, NativeArray<double> values)
        {
            CheckArray(values);
            Require(oh_unity_resident_upload(Handle(), Slot(slot),
                (IntPtr)NativeArrayUnsafeUtility.GetUnsafeReadOnlyPtr(values), (uint)Count));
        }

        public unsafe void Download(int slot, NativeArray<double> values)
        {
            CheckArray(values);
            Require(oh_unity_resident_download(Handle(), Slot(slot),
                (IntPtr)NativeArrayUnsafeUtility.GetUnsafePtr(values), (uint)Count));
        }

        public ulong SubmitAdd(int lhs, int rhs, int output)
        {
            if (lhs == output || rhs == output)
                throw new ArgumentException("Output slot must be distinct.");
            Require(oh_unity_resident_submit_add(Handle(), Slot(lhs), Slot(rhs),
                Slot(output), out ulong ticket));
            return ticket;
        }

        // Poll once per frame; terminal completion consumes this ticket.
        // True means terminal, not necessarily successful.
        public bool TryComplete(ulong ticket, out ResidentStatus operationStatus)
        {
            var result = oh_unity_resident_poll(Handle(), ticket, out uint done, out operationStatus);
            if (result == ResidentStatus.Busy)
            {
                operationStatus = ResidentStatus.Busy;
                return false;
            }
            Require(result);
            return done != 0;
        }

        // User-owned, serialized calls. No finalizer: Unity plugin lifetime is
        // caller-controlled. Dispose waits for active device work to drain.
        public void Dispose()
        {
            if (session == 0) return;
            Require(oh_unity_resident_close(session));
            session = 0;
        }
    }
}
