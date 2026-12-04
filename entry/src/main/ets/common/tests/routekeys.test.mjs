// routekeys.test.mjs — RouteKeys（UI 侧路由匹配键/判定）自测（node --test）
//
// 被测对象：mirror/routekeys.mjs（common/RouteKeys.ets 的逐行同构镜像）。
// 用例矩阵与 native/tests/test_netfilter.cpp（C++ NetFilter gtest）同源钉死：
// 两侧实现任何一侧语义漂移都会红。effective* 组合逻辑（allowManaged→
// allowGlobal→allowDefault→routesDisabled 四级顺序）在 C++ 侧是引擎本体，
// UI 侧只消费匹配键与判定——本文件用同序组合复刻矩阵，不复制引擎。
import test from 'node:test';
import assert from 'node:assert/strict';

import { RouteKeys } from './mirror/routekeys.mjs';

const {
  disabledKey, isDefault, isDisabled, isGlobal, isOwnSubnet, normalizeTarget, splitRoute,
} = RouteKeys;

/** gtest effectiveAddresses 同构组合（四级顺序一致） */
function effectiveAddresses(policy, addrs) {
  if (!policy.allowManaged) return [];
  if (policy.allowGlobal) return addrs;
  return addrs.filter((a) => !isGlobal(a));
}

/** gtest effectiveRoutes 同构组合（四级顺序一致） */
function effectiveRoutes(policy, routes) {
  if (!policy.allowManaged) return [];
  return routes.filter((r) => {
    if (!policy.allowGlobal && isGlobal(r)) return false;
    if (!policy.allowDefault && isDefault(r)) return false;
    if (isDisabled(r, policy.disabled)) return false;
    return true;
  });
}

test('allowManaged off：地址与路由全清', () => {
  const p = { allowManaged: false, allowGlobal: false, allowDefault: false, disabled: [] };
  assert.deepEqual(effectiveAddresses(p, ['10.0.0.5/24']), []);
  assert.deepEqual(effectiveRoutes(p, ['10.0.0.0/24', '8.8.8.0/24 via 10.0.0.1']), []);
});

test('allowGlobal off：只滤公网空间', () => {
  const p = { allowManaged: true, allowGlobal: false, allowDefault: false, disabled: [] };
  assert.deepEqual(effectiveAddresses(p, ['10.0.0.5/24', '8.8.8.8/32']), ['10.0.0.5/24']);
  assert.deepEqual(effectiveRoutes(p, ['10.0.0.0/24', '8.8.8.0/24 via 10.0.0.1']),
    ['10.0.0.0/24']);
});

test('allowGlobal on：公网段保留', () => {
  const p = { allowManaged: true, allowGlobal: true, allowDefault: false, disabled: [] };
  assert.deepEqual(effectiveAddresses(p, ['8.8.8.8/32']), ['8.8.8.8/32']);
  assert.deepEqual(effectiveRoutes(p, ['8.8.8.0/24 via 10.0.0.1']),
    ['8.8.8.0/24 via 10.0.0.1']);
});

test('非公网分类（私网/CGNAT/环回/链路本地/组播/ULA/v6 链路本地与组播）', () => {
  for (const c of ['100.64.0.1/10', '127.0.0.1/8', '169.254.1.1/16', '224.0.0.1/4',
    'fd00::1/8', 'fe80::1/10', '::1/128', 'ff02::1/8']) {
    assert.equal(isGlobal(c), false, c);
  }
  assert.equal(isGlobal('1.1.1.1/32'), true);
  assert.equal(isGlobal('172.32.0.1/12'), true);
  assert.equal(isGlobal('2001:db8::1/64'), true);
});

test('allowDefault off：只滤默认路由（可带 via 变体）', () => {
  const p = { allowManaged: true, allowGlobal: false, allowDefault: false, disabled: [] };
  assert.deepEqual(effectiveRoutes(p, ['0.0.0.0/0', '::/0 via fd00::1',
    '10.0.0.0/24', '172.16.1.0/24 via 10.0.0.1']),
  ['10.0.0.0/24', '172.16.1.0/24 via 10.0.0.1']);
  assert.deepEqual(effectiveAddresses(p, ['10.0.0.5/24']), ['10.0.0.5/24']);
});

test('逐条停用：via 全等命中 + 规范化命中 + 直连不误伤', () => {
  const p = {
    allowManaged: true, allowGlobal: false, allowDefault: false,
    disabled: [
      { target: '172.16.1.0/24', via: '10.0.0.1' },
      { target: '10.9.0.0/16', via: null },
    ],
  };
  assert.deepEqual(effectiveRoutes(p, ['172.16.1.0/24 via 10.0.0.1', '172.16.1.0/24',
    '10.9.3.4/16', '10.0.0.0/24']), ['172.16.1.0/24', '10.0.0.0/24']);
});

test('控制器改键（via 不同）自动恢复', () => {
  const p = {
    allowManaged: true, allowGlobal: false, allowDefault: false,
    disabled: [{ target: '10.0.0.0/24', via: '10.0.0.99' }],
  };
  assert.deepEqual(effectiveRoutes(p, ['10.0.0.0/24 via 10.0.0.1']),
    ['10.0.0.0/24 via 10.0.0.1']);
});

test('isOwnSubnet：本段网段判定（v4/v6/带 via）', () => {
  const addrs = ['10.0.0.5/24', 'fd00::abcd:1/64'];
  assert.equal(isOwnSubnet('10.0.0.0/24', addrs), true);
  assert.equal(isOwnSubnet('10.0.0.7/24 via 10.0.0.1', addrs), true);
  assert.equal(isOwnSubnet('fd00:0:0:0::/64', addrs), true);
  assert.equal(isOwnSubnet('10.0.1.0/24', addrs), false);
  assert.equal(isOwnSubnet('172.16.0.0/24', addrs), false);
});

test('默认路由变体', () => {
  assert.equal(isDefault('0.0.0.0/0'), true);
  assert.equal(isDefault('::/0 via fd00::1'), true);
  assert.equal(isDefault('0.0.0.0/1'), false);
});

test('规范化：地址回写 + 主机位归零 + v6 压缩输出与 inet_ntop 同形', () => {
  assert.equal(normalizeTarget('10.9.3.4/16'), '10.9.0.0/16');
  assert.equal(normalizeTarget('fd00:0:0:0::/64'), 'fd00::/64');
  assert.equal(normalizeTarget('fd00::abcd:1/64'), 'fd00::/64');
  assert.equal(normalizeTarget('2001:0db8:0000:0000:0000:0000:0000:0001/64'), '2001:db8::/64');
  assert.equal(normalizeTarget('0.0.0.0/0'), '0.0.0.0/0');
  assert.equal(normalizeTarget('::/0'), '::/0');
  assert.equal(normalizeTarget('172.16.1.99/24'), '172.16.1.0/24');
});

test('splitRoute：target 规范化 + via 原样；disabledKey 经由 null 表达直连', () => {
  assert.deepEqual(splitRoute('10.9.3.4/16 via 10.0.0.1'), ['10.9.0.0/16', '10.0.0.1']);
  assert.deepEqual(splitRoute('10.9.3.4/16'), ['10.9.0.0/16', '']);
  assert.deepEqual(disabledKey('172.16.1.7/24 via 10.0.0.1'),
    { target: '172.16.1.0/24', via: '10.0.0.1' });
  assert.deepEqual(disabledKey('10.9.3.4/16'), { target: '10.9.0.0/16', via: null });
  // via 全等匹配：直连路由不被带网关的停用键误伤
  const list = [{ target: '172.16.1.0/24', via: '10.0.0.1' }];
  assert.equal(isDisabled('172.16.1.0/24', list), false);
  assert.equal(isDisabled('172.16.1.9/24 via 10.0.0.1', list), true);
});
