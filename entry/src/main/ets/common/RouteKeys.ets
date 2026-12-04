// RouteKeys.ets — C++ NetFilter 的 UI 侧同口径镜像（仅匹配键与判定，不做数据面
// 过滤）。与 common/tests/mirror/routekeys.mjs 逐行同构（ArkTS 无本机单测框架，
// 镜像测试即回归锚）；公网判定/规范化口径对齐 native/runtime/NetFilter.h，
// 停用键 target 串跨进程比对（ArkTS 写串 → C++ 读串）依赖 v6 压缩输出与
// inet_ntop 同形。改任一侧必须同步另一侧并跑 node --test。
// ArkTS 类型承载（mirror 侧以注释形态存在；MIRROR-SKIP 行不进骨架比对）
export interface DisabledKey { // MIRROR-SKIP
  target: string; // MIRROR-SKIP
  via: string | null; // MIRROR-SKIP
} // MIRROR-SKIP

export class RouteKeys {
  // "10.0.0.0/24 via 10.0.0.1" → ["10.0.0.0/24", "10.0.0.1"]；target 规范化。
  // 分隔符取 " via "（路由契约形态），与 C++ NetFilter.splitRoute / 壳侧
  // ExtRuntime.routeInfo 同口径；按首个空格切分会把 via 关键字带进网关串
  static splitRoute(route: string): string[] {
    const idx = route.indexOf(' via ');
    if (idx < 0) {
      return [RouteKeys.normalizeTarget(route), ''];
    }
    return [RouteKeys.normalizeTarget(route.substring(0, idx)), route.substring(idx + 5)];
  }

  static ipOnly(cidr: string): string {
    const idx = cidr.indexOf('/');
    return idx < 0 ? cidr : cidr.substring(0, idx);
  }

  static prefixOf(cidr: string, dflt: number): number {
    const idx = cidr.indexOf('/');
    if (idx < 0) {
      return dflt;
    }
    const parsed = Number(cidr.substring(idx + 1));
    return !Number.isNaN(parsed) && Number.isFinite(parsed) ? Math.trunc(parsed) : dflt;
  }

  // 解析失败返回 null（保守：调用方按非公网/原样处理，不接管无法判定的串）
  static parseV4(s: string): number | null {
    const parts = s.split('.');
    if (parts.length !== 4) {
      return null;
    }
    let out = 0;
    for (const p of parts) {
      if (!/^\d+$/.test(p)) {
        return null;
      }
      const v = Number(p);
      if (v > 255) {
        return null;
      }
      out = out * 256 + v;
    }
    return out;
  }

  static networkCidr4(cidr: string): string {
    const ip = RouteKeys.parseV4(RouteKeys.ipOnly(cidr));
    if (ip === null) {
      return cidr;
    }
    const prefix = Math.max(0, Math.min(RouteKeys.prefixOf(cidr, 32), 32));
    const mask = prefix === 0 ? 0 : (0xffffffff >>> (32 - prefix)) << (32 - prefix);
    const n = (ip & mask) >>> 0;
    return `${(n >>> 24) & 0xff}.${(n >>> 16) & 0xff}.${(n >>> 8) & 0xff}.${n & 0xff}/${prefix}`;
  }

  // 无 inet_pton：按 `:` 分段十六进制解析为 8 组后转 16 字节（不支持 v4 映射尾段
  // "::ffff:1.2.3.4"——解析失败原样返回，与 C++ 仅在极端输入上存在口径差）
  static parseV6(s: string): Uint8Array | null {
    let head = s;
    let tail: string | null = null;
    const dc = s.indexOf('::');
    if (dc >= 0) {
      if (s.indexOf('::', dc + 2) >= 0) {
        return null;
      }
      head = s.substring(0, dc);
      tail = s.substring(dc + 2);
    }
    const headGroups: string[] = head === '' ? [] : head.split(':');
    const tailGroups: string[] = tail === null ? [] : (tail === '' ? [] : tail.split(':'));
    const groups: number[] = [];
    for (const g of headGroups.concat(tailGroups)) {
      if (!/^[0-9a-fA-F]{1,4}$/.test(g)) {
        return null;
      }
      groups.push(parseInt(g, 16));
    }
    if (tail === null && groups.length !== 8) {
      return null;
    }
    const missing = 8 - groups.length;
    if (tail !== null && missing < 0) {
      return null;
    }
    const full: number[] = tail === null ? groups
      : groups.slice(0, headGroups.length).concat(new Array<number>(missing).fill(0),
        groups.slice(headGroups.length));
    const bytes = new Uint8Array(16);
    for (let i = 0; i < 8; i++) {
      bytes[i * 2] = full[i] >> 8;
      bytes[i * 2 + 1] = full[i] & 0xff;
    }
    return bytes;
  }

  // RFC 5952 压缩（最长零组串 ≥2 才压缩、并列取最左）——与 inet_ntop 输出同形，
  // 停用键跨进程比对（ArkTS 写串 → C++ 读串）依赖这一点
  static formatV6(b: Uint8Array): string {
    const groups: number[] = [];
    for (let i = 0; i < 8; i++) {
      groups.push((b[i * 2] << 8) | b[i * 2 + 1]);
    }
    let bestStart = -1;
    let bestLen = 0;
    let curStart = -1;
    let curLen = 0;
    for (let i = 0; i < 8; i++) {
      if (groups[i] === 0) {
        if (curStart < 0) {
          curStart = i;
        }
        curLen++;
        if (curLen > bestLen) {
          bestStart = curStart;
          bestLen = curLen;
        }
      } else {
        curStart = -1;
        curLen = 0;
      }
    }
    if (bestLen < 2) {
      return groups.map((g: number): string => g.toString(16)).join(':');
    }
    const parts: string[] = [];
    for (let i = 0; i < 8; i++) {
      if (i < bestStart || i >= bestStart + bestLen) {
        parts.push(groups[i].toString(16));
      }
    }
    const head = parts.slice(0, bestStart).join(':');
    const tail = parts.slice(bestStart).join(':');
    return `${head}::${tail}`;
  }

  static networkCidr6(cidr: string): string {
    const bytes = RouteKeys.parseV6(RouteKeys.ipOnly(cidr));
    if (bytes === null) {
      return cidr;
    }
    const prefix = Math.max(0, Math.min(RouteKeys.prefixOf(cidr, 128), 128));
    for (let bit = prefix; bit < 128; bit++) {
      const byteIdx = Math.floor(bit / 8);
      bytes[byteIdx] = bytes[byteIdx] & (0xff ^ (1 << (7 - (bit % 8))));
    }
    return `${RouteKeys.formatV6(bytes)}/${prefix}`;
  }

  static normalizeTarget(cidr: string): string {
    return RouteKeys.ipOnly(cidr).indexOf('.') >= 0
      ? RouteKeys.networkCidr4(cidr) : RouteKeys.networkCidr6(cidr);
  }

  // v4 非公网：私网 10/8、172.16/12、192.168/16，CGNAT 100.64/10，
  // 环回 127/8，链路本地 169.254/16，组播/保留 224/4 及以上，未指定 0/8
  static isGlobalV4(ip: number): boolean {
    const p = (ip >>> 24) & 0xff;
    const q = (ip >>> 16) & 0xff;
    if (p === 0 || p === 10 || p === 127 || p >= 224) {
      return false;
    }
    if (p === 172 && q >= 16 && q <= 31) {
      return false;
    }
    if (p === 192 && q === 168) {
      return false;
    }
    if (p === 169 && q === 254) {
      return false;
    }
    if (p === 100 && q >= 64 && q <= 127) {
      return false;
    }
    return true;
  }

  // v6 非公网：ULA fc00::/7、链路本地 fe80::/10、组播 ff00::/8、:: 与 ::1
  static isGlobalV6(b: Uint8Array): boolean {
    if ((b[0] & 0xfe) === 0xfc) {
      return false;
    }
    if (b[0] === 0xfe && (b[1] & 0xc0) === 0x80) {
      return false;
    }
    if (b[0] === 0xff) {
      return false;
    }
    for (let i = 0; i < 15; i++) {
      if (b[i] !== 0) {
        return true;
      }
    }
    return false;
  }

  static isGlobal(cidr: string): boolean {
    const ip = RouteKeys.ipOnly(cidr);
    if (ip.indexOf('.') >= 0) {
      const v4 = RouteKeys.parseV4(ip);
      return v4 !== null && RouteKeys.isGlobalV4(v4);
    }
    const bytes = RouteKeys.parseV6(ip);
    if (bytes === null) {
      return false;
    }
    return RouteKeys.isGlobalV6(bytes);
  }

  static isDefault(route: string): boolean {
    const parts = RouteKeys.splitRoute(route);
    return parts[0] === '0.0.0.0/0' || parts[0] === '::/0';
  }

  // {target, via}；via null = 直连路由（等价 C++ hasVia=false）
  static disabledKey(route: string): DisabledKey {
    const parts = RouteKeys.splitRoute(route);
    return { target: parts[0], via: parts[1] === '' ? null : parts[1] };
  }

  static isDisabled(route: string, list: DisabledKey[]): boolean {
    const key = RouteKeys.disabledKey(route);
    for (const d of list) {
      if (d.target === key.target && d.via === key.via) {
        return true;
      }
    }
    return false;
  }

  static isOwnSubnet(route: string, addrs: string[]): boolean {
    const parts = RouteKeys.splitRoute(route);
    for (const a of addrs) {
      const n = RouteKeys.ipOnly(a).indexOf('.') >= 0
        ? RouteKeys.networkCidr4(a) : RouteKeys.networkCidr6(a);
      if (n === parts[0]) {
        return true;
      }
    }
    return false;
  }
}
