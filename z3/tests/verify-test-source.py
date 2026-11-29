from pathlib import Path
D=Path(__file__).resolve().parent.parent;s=(D/'module/zz9000eth.c').read_text()
for name,a,b in [('test-ioctl.c','    case ZZ9000ETH_GET_WIRE_DIAG:','    case ZZ9000ETH_TEST_RECOVERY:'),('test-txcache.c','    /* Preserve exactly the one existing synchronous completion read. */','    info->tx_busy = 0;'),('test-map.c','static int\nzz9000eth_machi_ok','\nvoid\nzz9000eth_autoconfig'),('test-map.c','static int zz_param(','struct mod_drv_data zz9000eth_drvdata')]:
 p=s.index(a);q=s.index(b,p);assert s[p:q] in (D/'tests'/name).read_text(), 'Stale extracted actual source in '+name
print('PASS all4 extracted test blocks exactly match current driver source')
