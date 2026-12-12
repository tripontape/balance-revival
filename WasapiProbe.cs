using System;
using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Threading;

namespace BalanceRevival
{
    [ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"),
        InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IDeviceEnumerator
    {
        int EnumAudioEndpoints(int flow, uint mask, out IntPtr devices);
        int GetDefaultAudioEndpoint(int flow, int role, out IntPtr device);
        [PreserveSig] int GetDevice([MarshalAs(UnmanagedType.LPWStr)] string id, out IDevice device);
    }

    [ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"),
        InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IDevice
    {
        [PreserveSig] int Activate(ref Guid iid, uint context, IntPtr parameters,
            [MarshalAs(UnmanagedType.IUnknown)] out object instance);
    }

    [ComImport, Guid("1CB9AD4C-DBFA-4C32-B178-C2F568A703B2"),
        InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IAudioClient
    {
        [PreserveSig] int Initialize(int mode, uint flags, long duration, long period, IntPtr format, IntPtr session);
        [PreserveSig] int GetBufferSize(out uint frames);
        [PreserveSig] int GetStreamLatency(out long latency);
        [PreserveSig] int GetCurrentPadding(out uint frames);
        [PreserveSig] int IsFormatSupported(int mode, IntPtr format, IntPtr closest);
        [PreserveSig] int GetMixFormat(out IntPtr format);
        [PreserveSig] int GetDevicePeriod(out long defaultPeriod, out long minimumPeriod);
        [PreserveSig] int Start();
        [PreserveSig] int Stop();
        [PreserveSig] int Reset();
        [PreserveSig] int SetEventHandle(IntPtr handle);
        [PreserveSig] int GetService(ref Guid iid, [MarshalAs(UnmanagedType.IUnknown)] out object service);
    }

    [ComImport, Guid("F294ACFC-3146-4483-A7BF-ADDCA7C260E2"),
        InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IRenderClient
    {
        [PreserveSig] int GetBuffer(uint frames, out IntPtr data);
        [PreserveSig] int ReleaseBuffer(uint frames, uint flags);
    }

    [ComImport, Guid("C8ADBD64-E71E-48A0-A4DE-185C395CD317"),
        InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface ICaptureClient
    {
        [PreserveSig] int GetBuffer(out IntPtr data, out uint frames, out uint flags,
            out ulong position, out ulong qpc);
        [PreserveSig] int ReleaseBuffer(uint frames);
    }

    sealed class AudioFormat : IDisposable
    {
        static readonly Guid Pcm = new Guid("00000001-0000-0010-8000-00AA00389B71");
        static readonly Guid Float = new Guid("00000003-0000-0010-8000-00AA00389B71");
        public readonly IntPtr Pointer;
        public readonly int Rate, Channels, Bits, ValidBits, BytesPerFrame;
        public readonly bool IsFloat;

        AudioFormat(IntPtr pointer)
        {
            Pointer = pointer;
            Channels = Marshal.ReadInt16(pointer, 2);
            Rate = Marshal.ReadInt32(pointer, 4);
            BytesPerFrame = Marshal.ReadInt16(pointer, 12);
            Bits = Marshal.ReadInt16(pointer, 14);
            int tag = (ushort)Marshal.ReadInt16(pointer);
            ValidBits = tag == 65534 ? Marshal.ReadInt16(pointer, 18) : Bits;
            Guid subtype = tag == 65534 ? Marshal.PtrToStructure<Guid>(IntPtr.Add(pointer, 24))
                : tag == 1 ? Pcm : tag == 3 ? Float : Guid.Empty;
            IsFloat = subtype == Float;
            if (Channels != 2 || BytesPerFrame != Channels * Bits / 8 ||
                !(IsFloat && Bits == 32 || subtype == Pcm && (Bits == 16 || Bits == 24 || Bits == 32)))
            {
                Dispose();
                throw new NotSupportedException("Expected stereo integer PCM or stereo float32.");
            }
        }

        public static AudioFormat Mix(IAudioClient client)
        {
            IntPtr format;
            Probe.Check(client.GetMixFormat(out format), "GetMixFormat");
            return new AudioFormat(format);
        }

        public static AudioFormat StereoPcm(int rate, int bits, int valid)
        {
            IntPtr format = Marshal.AllocCoTaskMem(40);
            int stride = bits / 4;
            Marshal.WriteInt16(format, 0, unchecked((short)65534));
            Marshal.WriteInt16(format, 2, 2);
            Marshal.WriteInt32(format, 4, rate);
            Marshal.WriteInt32(format, 8, rate * stride);
            Marshal.WriteInt16(format, 12, (short)stride);
            Marshal.WriteInt16(format, 14, (short)bits);
            Marshal.WriteInt16(format, 16, 22);
            Marshal.WriteInt16(format, 18, (short)valid);
            Marshal.WriteInt32(format, 20, 3);
            Marshal.StructureToPtr(Pcm, IntPtr.Add(format, 24), false);
            return new AudioFormat(format);
        }

        public void Write(byte[] data, int offset, double sample)
        {
            if (IsFloat)
            {
                WriteInteger(data, offset, BitConverter.SingleToInt32Bits((float)sample));
                return;
            }
            int value = (int)Math.Round(sample * (1L << (ValidBits - 1)));
            WriteInteger(data, offset, value << (Bits - ValidBits));
        }

        void WriteInteger(byte[] data, int offset, int value)
        {
            for (int index = 0; index < Bits / 8; index++)
                data[offset + index] = unchecked((byte)(value >> (index * 8)));
        }

        public double Read(byte[] data, int offset)
        {
            if (IsFloat) return BitConverter.ToSingle(data, offset);
            int value = (sbyte)data[offset + Bits / 8 - 1];
            for (int index = Bits / 8 - 2; index >= 0; index--)
                value = (value << 8) | data[offset + index];
            return value / (double)(1L << (Bits - 1));
        }

        public override string ToString()
        {
            return string.Format(CultureInfo.InvariantCulture, "{0} Hz, 2 ch, {1}",
                Rate, IsFloat ? "float32" : ValidBits + "/" + Bits + "-bit PCM");
        }

        public void Dispose() { Marshal.FreeCoTaskMem(Pointer); }
    }

    sealed class Stream : IDisposable
    {
        public IAudioClient Client { get; private set; }
        readonly IDevice device;
        public AudioFormat Format { get; private set; }
        public uint BufferFrames { get; private set; }
        public object Service { get; private set; }
        public long StreamLatency { get; private set; }
        public AutoResetEvent Ready { get; private set; }
        bool started;

        public Stream(IDeviceEnumerator devices, string id)
        {
            Probe.Check(devices.GetDevice(id, out device), "GetDevice " + id);
            try { Activate(); }
            catch { Marshal.ReleaseComObject(device); throw; }
        }

        void Activate()
        {
            Guid iid = typeof(IAudioClient).GUID;
            object client;
            Probe.Check(device.Activate(ref iid, 23, IntPtr.Zero, out client), "Activate IAudioClient");
            Client = (IAudioClient)client;
        }

        public void Open(bool capture, int rate, int bits, int valid, double milliseconds, bool events)
        {
            int mode = rate == 0 ? 0 : 1;
            Format = rate == 0 ? AudioFormat.Mix(Client) : AudioFormat.StereoPcm(rate, bits, valid);
            long duration = (long)Math.Round(milliseconds * 10000);
            long period = mode == 0 ? 0 : duration;
            uint flags = events ? 0x00040000u : 0u;
            int status = Client.Initialize(mode, flags, duration, period, Format.Pointer, IntPtr.Zero);
            if (status == unchecked((int)0x88890019) && mode == 1)
            {
                uint aligned;
                Probe.Check(Client.GetBufferSize(out aligned), "GetBufferSize for alignment");
                Marshal.ReleaseComObject(Client);
                Client = null;
                Activate();
                duration = (long)Math.Round(aligned * 10000000.0 / Format.Rate);
                status = Client.Initialize(mode, flags, duration, duration, Format.Pointer, IntPtr.Zero);
            }
            Probe.Check(status, (capture ? "Capture" : "Render") + " Initialize");
            if (events)
            {
                Ready = new AutoResetEvent(false);
                Probe.Check(Client.SetEventHandle(Ready.SafeWaitHandle.DangerousGetHandle()), "SetEventHandle");
            }
            uint buffer;
            Probe.Check(Client.GetBufferSize(out buffer), "GetBufferSize");
            BufferFrames = buffer;
            long streamLatency;
            Probe.Check(Client.GetStreamLatency(out streamLatency), "GetStreamLatency");
            StreamLatency = streamLatency;
            Guid iid = capture ? typeof(ICaptureClient).GUID : typeof(IRenderClient).GUID;
            object service;
            Probe.Check(Client.GetService(ref iid, out service), "GetService");
            Service = service;
        }

        public void Start()
        {
            Probe.Check(Client.Start(), "Start");
            started = true;
        }

        public void Dispose()
        {
            if (started) Client.Stop();
            if (Service != null) Marshal.ReleaseComObject(Service);
            if (Client != null) Marshal.ReleaseComObject(Client);
            Marshal.ReleaseComObject(device);
            if (Format != null) Format.Dispose();
            if (Ready != null) Ready.Dispose();
        }
    }

    public static class Probe
    {
        static readonly Guid Enumerator = new Guid("BCDE0395-E52F-467C-8E3D-C4579291692E");
        static readonly int[] Tones = { 997, 1511 };
        const double Level = 0.063095734448; // -24 dBFS peak per output

        [DllImport("winmm.dll")] static extern uint timeBeginPeriod(uint period);
        [DllImport("winmm.dll")] static extern uint timeEndPeriod(uint period);
        [DllImport("avrt.dll", CharSet = CharSet.Unicode)]
        static extern IntPtr AvSetMmThreadCharacteristics(string taskName, out uint taskIndex);
        [DllImport("avrt.dll")] static extern bool AvRevertMmThreadCharacteristics(IntPtr handle);

        internal static void Check(int result, string operation)
        {
            if (result < 0) throw new COMException(operation + " failed (0x" + result.ToString("X8") + ")", result);
        }

        static void Print(string format, params object[] args)
        {
            Console.WriteLine(string.Format(CultureInfo.InvariantCulture, format, args));
        }

        public static void ListFormats(string id)
        {
            var devices = (IDeviceEnumerator)Activator.CreateInstance(Type.GetTypeFromCLSID(Enumerator, true));
            try
            {
                using (var stream = new Stream(devices, id))
                using (var mix = AudioFormat.Mix(stream.Client))
                {
                    Print("{0} shared mix: {1}", id, mix);
                    long normal, minimum;
                    Check(stream.Client.GetDevicePeriod(out normal, out minimum), "GetDevicePeriod");
                    Print("  Default/minimum device period: {0:F3}/{1:F3} ms", normal / 10000.0, minimum / 10000.0);
                    foreach (int rate in new[] { 44100, 48000, 88200, 96000, 176400, 192000 })
                    {
                        foreach (int bits in new[] { 16, 24, 32 })
                        using (var format = AudioFormat.StereoPcm(rate, bits, Math.Min(bits, 24)))
                        {
                            int result = stream.Client.IsFormatSupported(1, format.Pointer, IntPtr.Zero);
                            Print("  {0}: {1}", format, result == 0 ? "supported" : "0x" + result.ToString("X8"));
                        }
                    }
                }
            }
            finally { Marshal.ReleaseComObject(devices); }
        }

        public static bool Run(string output, string input, int rate, int bits, int valid,
            double milliseconds, int seconds, bool events = true, bool captureFirst = true,
            bool latency = false)
        {
            if (events && rate == 0) throw new ArgumentException("Event-driven mode requires exclusive format.");
            var devices = (IDeviceEnumerator)Activator.CreateInstance(Type.GetTypeFromCLSID(Enumerator, true));
            bool timerSet = !events && timeBeginPeriod(1) == 0;
            try
            {
                using (var render = new Stream(devices, output))
                using (var capture = new Stream(devices, input))
                {
                    if (captureFirst)
                    {
                        capture.Open(true, rate, bits, valid, milliseconds, events);
                        render.Open(false, rate, bits, valid, milliseconds, events);
                    }
                    else
                    {
                        render.Open(false, rate, bits, valid, milliseconds, events);
                        capture.Open(true, rate, bits, valid, milliseconds, events);
                    }
                    Print("Render: {0}, buffer {1} frames, reported stream latency {2:F3} ms",
                        render.Format, render.BufferFrames, render.StreamLatency / 10000.0);
                    Print("Capture: {0}, buffer {1} frames, reported stream latency {2:F3} ms",
                        capture.Format, capture.BufferFrames, capture.StreamLatency / 10000.0);
                    uint taskIndex;
                    IntPtr scheduler = AvSetMmThreadCharacteristics("Pro Audio", out taskIndex);
                    try { return RunDuplex(render, capture, seconds, latency); }
                    finally
                    {
                        if (scheduler != IntPtr.Zero) AvRevertMmThreadCharacteristics(scheduler);
                    }
                }
            }
            finally
            {
                if (timerSet) timeEndPeriod(1);
                Marshal.ReleaseComObject(devices);
            }
        }

        public static void CheckOpen(string id, bool capture, int rate, double milliseconds)
        {
            var devices = (IDeviceEnumerator)Activator.CreateInstance(Type.GetTypeFromCLSID(Enumerator, true));
            try
            {
                using (var stream = new Stream(devices, id))
                {
                    stream.Open(capture, rate, 32, 24, milliseconds, true);
                    Print("{0} opened: {1}, {2} frames",
                        capture ? "Capture" : "Render", stream.Format, stream.BufferFrames);
                }
            }
            finally { Marshal.ReleaseComObject(devices); }
        }

        static bool RunDuplex(Stream render, Stream capture, int seconds, bool measureLatency)
        {
            var output = (IRenderClient)render.Service;
            var input = (ICaptureClient)capture.Service;
            byte[] written = new byte[render.BufferFrames * render.Format.BytesPerFrame];
            byte[] received = new byte[capture.BufferFrames * capture.Format.BytesPerFrame];
            var metrics = new CaptureMetrics(capture.Format.Rate);
            uint renderEmpty = 0, discontinuities = 0, timestampErrors = 0, silent = 0, timeouts = 0;
            ulong? nextCapturePosition = null;
            ulong missingFrames = 0;
            long lastRender = 0, lastCapture = 0, maxRenderGap = 0, maxCaptureGap = 0;
            bool events = render.Ready != null;
            WaitHandle[] handles = events ? new WaitHandle[] { capture.Ready, render.Ready } : null;
            var latency = measureLatency ? new LatencyProbe() : null;
            long submitted = 0;
            Fill(render.Format, output, written, render.BufferFrames, ref submitted, latency);
            capture.Start();
            render.Start();
            var watch = Stopwatch.StartNew();
            using var process = Process.GetCurrentProcess();
            TimeSpan cpu = process.TotalProcessorTime;
            while (watch.Elapsed.TotalSeconds < seconds)
            {
                if (events)
                {
                    int signaled = WaitHandle.WaitAny(handles, 100);
                    if (signaled == WaitHandle.WaitTimeout) { timeouts++; continue; }
                    if (signaled == 1 || render.Ready.WaitOne(0))
                    {
                        ObserveWake(ref lastRender, ref maxRenderGap);
                        Fill(render.Format, output, written, render.BufferFrames, ref submitted, latency);
                    }
                    if (signaled == 1 && !capture.Ready.WaitOne(0)) continue;
                }
                else
                {
                    uint padding;
                    Check(render.Client.GetCurrentPadding(out padding), "Render GetCurrentPadding");
                    if (padding == 0) renderEmpty++;
                    if (padding < render.BufferFrames)
                    {
                        ObserveWake(ref lastRender, ref maxRenderGap);
                        Fill(render.Format, output, written, render.BufferFrames - padding, ref submitted, latency);
                    }
                }

                while (true)
                {
                    IntPtr data;
                    uint frames, flags;
                    ulong position, qpc;
                    int result = input.GetBuffer(out data, out frames, out flags, out position, out qpc);
                    long delivered = measureLatency ? Stopwatch.GetTimestamp() : 0;
                    Check(result, "Capture GetBuffer");
                    if (frames == 0) break;
                    ObserveWake(ref lastCapture, ref maxCaptureGap);
                    try
                    {
                        if ((flags & 1) != 0 && metrics.Frames > 0) discontinuities++;
                        if ((flags & 4) != 0)
                        {
                            timestampErrors++;
                            nextCapturePosition = null;
                        }
                        else
                        {
                            if (nextCapturePosition.HasValue && position > nextCapturePosition.Value)
                                missingFrames += position - nextCapturePosition.Value;
                            nextCapturePosition = position + frames;
                        }
                        if ((flags & 2) != 0) silent += frames;
                        int bytes = checked((int)(frames * capture.Format.BytesPerFrame));
                        if (received.Length < bytes) Array.Resize(ref received, bytes);
                        if ((flags & 2) == 0) Marshal.Copy(data, received, 0, bytes);
                        else Array.Clear(received, 0, bytes);
                        metrics.Add(capture.Format, received, (int)frames);
                        if (measureLatency) latency.Detect(capture.Format, received, (int)frames, delivered);
                    }
                    finally { Check(input.ReleaseBuffer(frames), "Capture ReleaseBuffer"); }
                    if (events) break;
                }
                if (!events) Thread.Sleep(1);
            }
            Print("Elapsed {0:F3} s, rendered {1} frames, captured {2} frames",
                watch.Elapsed.TotalSeconds, submitted, metrics.Frames);
            Print("Capture discontinuities {0}, timestamp errors {1}, silent frames {2}, empty render polls {3}",
                discontinuities, timestampErrors, silent, renderEmpty);
            Print("Capture position gaps {0} frames, event wait timeouts {1}", missingFrames, timeouts);
            Print("Longest interval between render writes / capture packets: {0:F2} / {1:F2} ms",
                maxRenderGap * 1000.0 / Stopwatch.Frequency, maxCaptureGap * 1000.0 / Stopwatch.Frequency);
            double elapsed = watch.Elapsed.TotalSeconds;
            double capturedRatio = metrics.Frames / (capture.Format.Rate * elapsed);
            double renderedRatio = (submitted - render.BufferFrames) / (render.Format.Rate * elapsed);
            Print("Captured and rendered/nominal frame counts: {0:P2} / {1:P2}", capturedRatio, renderedRatio);
            Print("Probe process CPU time per wall time: {0:P1} of one logical CPU",
                (process.TotalProcessorTime - cpu).TotalSeconds / elapsed);
            bool routing;
            if (measureLatency)
            {
                metrics.PrintPeaks();
                routing = latency.Report();
            }
            else routing = metrics.Report();
            return routing && discontinuities == 0 && renderEmpty == 0 && timestampErrors == 0
                && missingFrames == 0 && timeouts == 0 && capturedRatio >= 0.98 && capturedRatio <= 1.02
                && renderedRatio >= 0.98 && renderedRatio <= 1.02;
        }

        static void ObserveWake(ref long previous, ref long maximum)
        {
            long now = Stopwatch.GetTimestamp();
            if (previous != 0) maximum = Math.Max(maximum, now - previous);
            previous = now;
        }

        static void Fill(AudioFormat format, IRenderClient output, byte[] bytes, uint frames,
            ref long submitted, LatencyProbe latency)
        {
            int firstSignal = format.Rate / 4;
            int fade = format.Rate / 100;
            bool containsMarker = false;
            for (int frame = 0; frame < frames; frame++)
            {
                long sample = submitted + frame - firstSignal;
                double gain = Level * Math.Max(0, Math.Min(1, sample / (double)fade));
                if (latency != null)
                {
                    long period = sample % format.Rate;
                    containsMarker |= sample >= 0 && period == 0;
                    gain = sample >= 0 && period < format.Rate / 20 ? Level : 0;
                }
                for (int channel = 0; channel < 2; channel++)
                {
                    double phase = 2 * Math.PI * Tones[channel] * (sample % format.Rate) / format.Rate;
                    format.Write(bytes, frame * format.BytesPerFrame + channel * format.Bits / 8,
                        gain * Math.Sin(phase));
                }
            }
            IntPtr buffer;
            Check(output.GetBuffer(frames, out buffer), "Render GetBuffer");
            long committed;
            try { Marshal.Copy(bytes, 0, buffer, checked((int)(frames * format.BytesPerFrame))); }
            finally
            {
                committed = containsMarker ? Stopwatch.GetTimestamp() : 0;
                Check(output.ReleaseBuffer(frames, 0), "Render ReleaseBuffer");
            }
            if (containsMarker) latency.Submit(committed);
            submitted += frames;
        }

        sealed class LatencyProbe
        {
            const double Threshold = 0.00316227766; // -50 dBFS
            readonly System.Collections.Generic.List<double>[] measurements =
            {
                new System.Collections.Generic.List<double>(), new System.Collections.Generic.List<double>()
            };
            readonly bool[] detected = new bool[2];
            readonly int[] consecutive = new int[2];
            long submitted;
            int markers;

            public void Submit(long timestamp)
            {
                submitted = timestamp;
                markers++;
                Array.Clear(detected, 0, detected.Length);
                Array.Clear(consecutive, 0, consecutive.Length);
            }

            public void Detect(AudioFormat format, byte[] samples, int frames, long delivered)
            {
                if (submitted == 0 || markers == 1) return; // Warm-up marker.
                double delay = (delivered - submitted) * 1000.0 / Stopwatch.Frequency;
                if (delay < 0 || delay > 250) return;
                for (int channel = 0; channel < 2; channel++)
                {
                    if (detected[channel]) continue;
                    for (int frame = 0; frame < frames; frame++)
                    {
                        double sample = format.Read(samples, frame * format.BytesPerFrame + channel * format.Bits / 8);
                        consecutive[channel] = Math.Abs(sample) >= Threshold ? consecutive[channel] + 1 : 0;
                        if (consecutive[channel] < 4) continue;
                        detected[channel] = true;
                        measurements[channel].Add(delay);
                        break;
                    }
                }
            }

            public bool Report()
            {
                bool complete = true;
                for (int channel = 0; channel < 2; channel++)
                {
                    var values = measurements[channel];
                    complete &= values.Count >= 3 && values.Count == markers - 1;
                    if (values.Count == 0)
                    {
                        Print("Input {0}: no returned markers above threshold", channel == 0 ? "L" : "R");
                        continue;
                    }
                    values.Sort();
                    double median = (values[(values.Count - 1) / 2] + values[values.Count / 2]) / 2;
                    Print("Input {0}: {1}/{2} markers, app round trip min/median/max {3:F2}/{4:F2}/{5:F2} ms",
                        channel == 0 ? "L" : "R", values.Count, markers - 1, values[0], median, values[values.Count - 1]);
                }
                return complete;
            }
        }

        sealed class CaptureMetrics
        {
            readonly double[][] sine = new double[2][];
            readonly double[][] cosine = new double[2][];
            readonly double[,] sumSin = new double[2, 2], sumCos = new double[2, 2];
            readonly double[,] tonePower = new double[2, 2];
            readonly double[] squared = new double[2], peak = new double[2];
            readonly double[] minimumTonePower = { double.PositiveInfinity, double.PositiveInfinity };
            readonly double[] maximumTonePower = new double[2];
            readonly int rate;
            long analyzed;
            int completedWindows;
            readonly int window;
            public long Frames { get; private set; }

            public CaptureMetrics(int rate)
            {
                this.rate = rate;
                window = rate / 10;
                for (int tone = 0; tone < 2; tone++)
                {
                    sine[tone] = new double[rate];
                    cosine[tone] = new double[rate];
                    for (int sample = 0; sample < rate; sample++)
                    {
                        double phase = 2 * Math.PI * Tones[tone] * sample / rate;
                        sine[tone][sample] = Math.Sin(phase);
                        cosine[tone][sample] = Math.Cos(phase);
                    }
                }
            }

            public void Add(AudioFormat format, byte[] bytes, int frames)
            {
                for (int frame = 0; frame < frames; frame++, Frames++)
                {
                    if (Frames < rate / 2) continue;
                    int index = (int)(analyzed % rate);
                    for (int channel = 0; channel < 2; channel++)
                    {
                        double sample = format.Read(bytes, frame * format.BytesPerFrame + channel * format.Bits / 8);
                        squared[channel] += sample * sample;
                        peak[channel] = Math.Max(peak[channel], Math.Abs(sample));
                        for (int tone = 0; tone < 2; tone++)
                        {
                            sumSin[channel, tone] += sample * sine[tone][index];
                            sumCos[channel, tone] += sample * cosine[tone][index];
                        }
                    }
                    analyzed++;
                    if (analyzed % window == 0)
                    {
                        for (int channel = 0; channel < 2; channel++)
                        for (int tone = 0; tone < 2; tone++)
                        {
                            double x = sumSin[channel, tone] / window;
                            double y = sumCos[channel, tone] / window;
                            double power = 4 * (x * x + y * y);
                            tonePower[channel, tone] += power;
                            if (channel == tone)
                            {
                                minimumTonePower[channel] = Math.Min(minimumTonePower[channel], power);
                                maximumTonePower[channel] = Math.Max(maximumTonePower[channel], power);
                            }
                            sumSin[channel, tone] = sumCos[channel, tone] = 0;
                        }
                        completedWindows++;
                    }
                }
            }

            static double Db(double amplitude) { return 20 * Math.Log10(amplitude); }

            public void PrintPeaks()
            {
                Print("Captured peak L/R after warm-up: {0:F2}/{1:F2} dBFS", Db(peak[0]), Db(peak[1]));
            }

            public bool Report()
            {
                if (completedWindows == 0) { Print("No audio samples available for analysis."); return false; }
                bool passed = true;
                for (int channel = 0; channel < 2; channel++)
                {
                    var levels = new double[2];
                    for (int tone = 0; tone < 2; tone++)
                        levels[tone] = Db(Math.Sqrt(tonePower[channel, tone] / completedWindows));
                    double rms = Math.Sqrt(squared[channel] / analyzed);
                    bool detected = levels[channel] > -95 && levels[channel] - levels[1 - channel] > 15
                        && levels[channel] > Db(rms) - 6 && peak[channel] < 0.999;
                    double variation = maximumTonePower[channel] > 0
                        ? 10 * Math.Log10(maximumTonePower[channel] / minimumTonePower[channel])
                        : double.PositiveInfinity;
                    bool steady = variation <= 12;
                    Print("Input {0}: peak {1:F2}, RMS {2:F2}, {3} Hz {4:F2}, {5} Hz {6:F2} dBFS | {7}",
                        channel == 0 ? "L" : "R", Db(peak[channel]), Db(rms), Tones[0], levels[0],
                        Tones[1], levels[1], detected ? "routing OK" : "routing not verified");
                    Print("  Assigned tone range across 100 ms windows: {0:F2} dB{1}", variation,
                        steady ? "" : " (unstable level)");
                    passed &= detected && steady;
                }
                return passed;
            }
        }
    }
}
