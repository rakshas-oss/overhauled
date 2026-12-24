using System;
using NUnit.Framework;
using Unity.Collections;
using Unity.Jobs;

namespace Rakshas.Overhauled.Tests
{
    public class MathFabricJobTests
    {
        [Test]
        public void RejectsUncreatedBuffersBeforeNativeCall()
        {
            Assert.Throws<ArgumentException>(() => MathFabricJobs.ScheduleDot(default, default, default, default));
        }

        [Test, Category("RequiresNativePlugin")]
        public void DependencyChainProducesExpectedResults()
        {
            using (var a = new NativeArray<double>(new double[] { 1, 2, 3 }, Allocator.TempJob))
            using (var b = new NativeArray<double>(new double[] { 4, 5, 6 }, Allocator.TempJob))
            using (var sum = new NativeArray<double>(3, Allocator.TempJob))
            using (var dot = new NativeArray<double>(1, Allocator.TempJob))
            using (var addStatus = new NativeArray<uint>(1, Allocator.TempJob))
            using (var dotStatus = new NativeArray<uint>(1, Allocator.TempJob))
            {
                var first = MathFabricJobs.ScheduleAdd(a, b, sum, addStatus);
                try
                {
                    // Inputs here are known finite and non-overflowing. For arbitrary
                    // inputs, complete and inspect addStatus before consuming sum.
                    var second = MathFabricJobs.ScheduleDot(sum, b, dot, dotStatus, first);
                    second.Complete();
                    Assert.AreEqual(0u, addStatus[0]);
                    Assert.AreEqual(0u, dotStatus[0]);
                }
                finally { first.Complete(); }
                Assert.AreEqual(109d, dot[0]);
            }
        }

        [Test, Category("RequiresNativePlugin")]
        public void ReportsNumericalFailureWithoutThrowingInWorker()
        {
            using (var a = new NativeArray<double>(new double[] { double.NaN }, Allocator.TempJob))
            using (var b = new NativeArray<double>(new double[] { 2 }, Allocator.TempJob))
            using (var result = new NativeArray<double>(new double[] { 9 }, Allocator.TempJob))
            using (var status = new NativeArray<uint>(1, Allocator.TempJob))
            {
                JobHandle handle = MathFabricJobs.ScheduleDot(a, b, result, status);
                handle.Complete();
                Assert.AreNotEqual(0u, status[0]);
                Assert.AreEqual(9d, result[0]);
            }
        }
    }
}
