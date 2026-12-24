using System;
using NUnit.Framework;

namespace Rakshas.Overhauled.Tests
{
    public class MathFabricTests
    {
        [Test]
        public void RejectsInvalidBuffersBeforeNativeCall()
        {
            Assert.Throws<ArgumentException>(() => MathFabric.Dot(new double[1], new double[2]));
            Assert.Throws<ArgumentException>(() => MathFabric.Dot(new double[65537], new double[65537]));
            var value = new double[1];
            Assert.Throws<ArgumentException>(() => MathFabric.Add(value, value, value));
        }

        [Test, Category("RequiresNativePlugin")]
        public void NativeReferenceOperations()
        {
            var a = new double[] { 1, 2, 3 };
            var b = new double[] { 4, 5, 6 };
            var output = new double[3];
            Assert.AreEqual(32, MathFabric.Dot(a, b));
            MathFabric.Add(a, b, output);
            CollectionAssert.AreEqual(new double[] { 5, 7, 9 }, output);
            Assert.Throws<InvalidOperationException>(() => MathFabric.Dot(new double[] { double.NaN }, new double[] { 1 }));
        }
    }
}
