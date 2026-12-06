# Read-only: dump every BSS the WLAN service knows (after a scan) with its raw IE list.
$src = @"
using System; using System.Runtime.InteropServices; using System.Text; using System.Collections.Generic;
public static class BssIe {
  [DllImport("wlanapi.dll")] static extern int WlanOpenHandle(uint v, IntPtr r, out uint nv, out IntPtr h);
  [DllImport("wlanapi.dll")] static extern int WlanEnumInterfaces(IntPtr h, IntPtr r, out IntPtr list);
  [DllImport("wlanapi.dll")] static extern int WlanGetNetworkBssList(IntPtr h, ref Guid g, IntPtr ssid, int type, bool sec, IntPtr r, out IntPtr list);
  [DllImport("wlanapi.dll")] static extern void WlanFreeMemory(IntPtr p);
  public static List<string> Dump() {
    var o = new List<string>(); uint nv; IntPtr h, il, bl;
    WlanOpenHandle(2, IntPtr.Zero, out nv, out h);
    WlanEnumInterfaces(h, IntPtr.Zero, out il);
    if (Marshal.ReadInt32(il, 0) < 1) { o.Add("no WLAN interface"); return o; }
    Guid g = (Guid)Marshal.PtrToStructure(new IntPtr(il.ToInt64() + 8), typeof(Guid));
    int rc = WlanGetNetworkBssList(h, ref g, IntPtr.Zero, 3, false, IntPtr.Zero, out bl);
    if (rc != 0) { o.Add("WlanGetNetworkBssList rc " + rc); return o; }
    int n = Marshal.ReadInt32(bl, 4);
    o.Add("raw BSS entries: " + n);
    for (int i = 0; i < n; i++) {
      long e = bl.ToInt64() + 8 + (long)i * 360;              // WLAN_BSS_ENTRY = 360 bytes
      int sl = Marshal.ReadInt32(new IntPtr(e));
      byte[] s = new byte[32]; Marshal.Copy(new IntPtr(e + 4), s, 0, 32);
      string ssid = Encoding.UTF8.GetString(s, 0, Math.Min(sl, 32));
      byte[] b = new byte[6]; Marshal.Copy(new IntPtr(e + 40), b, 0, 6);
      int rssi = Marshal.ReadInt32(new IntPtr(e + 56));
      int freq = Marshal.ReadInt32(new IntPtr(e + 92));
      int ieOff = Marshal.ReadInt32(new IntPtr(e + 352)), ieSz = Marshal.ReadInt32(new IntPtr(e + 356));
      byte[] ie = new byte[ieSz]; Marshal.Copy(new IntPtr(e + ieOff), ie, 0, ieSz);
      var sb = new StringBuilder();
      sb.AppendFormat("== {0,-24} {1} {2} dBm {3} kHz ie {4} B\n", ssid, BitConverter.ToString(b), rssi, freq, ieSz);
      int p = 0;
      while (p + 2 <= ie.Length) {
        int id = ie[p], len = ie[p + 1];
        if (p + 2 + len > ie.Length) { sb.AppendFormat("   TRUNC id {0} len {1} at {2}\n", id, len, p); break; }
        string ext = "";
        if (id == 255 && len > 0) ext = " ext " + ie[p + 2];
        if (id == 221 && len >= 4) ext = string.Format(" vendor {0:X2}{1:X2}{2:X2}-{3}", ie[p+2], ie[p+3], ie[p+4], ie[p+5]);
        string hex = BitConverter.ToString(ie, p + 2, Math.Min(len, 24));
        sb.AppendFormat("   id {0,3} len {1,3}{2}  {3}{4}\n", id, len, ext, hex, len > 24 ? "..." : "");
        p += 2 + len;
      }
      o.Add(sb.ToString());
    }
    WlanFreeMemory(bl); WlanFreeMemory(il);
    return o;
  }
}
"@
Add-Type -TypeDefinition $src
[BssIe]::Dump()
