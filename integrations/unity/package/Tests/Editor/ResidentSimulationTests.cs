using System;
using System.Diagnostics;
using System.Threading;
using NUnit.Framework;
using Unity.Collections;

namespace Rakshas.Overhauled.Tests
{
    public class ResidentSimulationTests
    {
        [Test]
        public void InvalidArgumentsRejectBeforeNativeCall()
        {
            Assert.Throws<ArgumentException>(() => new ResidentSimulation(-1, 1));
            Assert.Throws<ArgumentException>(() => new ResidentSimulation(0, 65537));
        }

        [Test, Category("RequiresNativePlugin"), Category("RequiresSyclDevice")]
        public void ChainOnDeviceThenDownloadOnce()
        {
            var query = ResidentSimulation.QueryDeviceCount(out uint count);
            if (query == ResidentStatus.Unavailable || (query == ResidentStatus.Ok && count == 0))
                Assert.Ignore("No SYCL device available.");
            Assert.AreEqual(ResidentStatus.Ok, query);
            using (var session = new ResidentSimulation(0, 3))
            using (var a = new NativeArray<double>(new double[] { 1, 2, 3 }, Allocator.Temp))
            using (var b = new NativeArray<double>(new double[] { 4, 5, 6 }, Allocator.Temp))
            using (var output = new NativeArray<double>(3, Allocator.Temp))
            {
                session.Upload(0, a);
                session.Upload(1, b);
                ulong first = session.SubmitAdd(0, 1, 2);
                Assert.Throws<InvalidOperationException>(() => session.SubmitAdd(0, 1, 3));
                Assert.AreEqual(ResidentStatus.Ok, Wait(session, first));
                ulong second = session.SubmitAdd(2, 1, 3);
                Assert.AreEqual(ResidentStatus.Ok, Wait(session, second));
                session.Download(3, output);
                CollectionAssert.AreEqual(new double[] { 9, 12, 15 }, output.ToArray());
                Assert.Throws<InvalidOperationException>(() => session.TryComplete(first, out _));
            }
        }

        private static ResidentStatus Wait(ResidentSimulation session, ulong ticket)
        {
            var timer = Stopwatch.StartNew();
            while (timer.Elapsed < TimeSpan.FromSeconds(10))
            {
                if (session.TryComplete(ticket, out ResidentStatus status)) return status;
                Thread.Sleep(1);
            }
            Assert.Fail("Resident completion timed out; outcome remains unknown until drained.");
            return ResidentStatus.Unavailable;
        }
    }
}
