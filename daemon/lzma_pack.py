"""python lzma_pack.py entrada saida : LZMA cru lc=0 lp=2 pb=2 (formato de fx30_lzma.h)"""
import lzma,sys
b=open(sys.argv[1],'rb').read();best=None
for nice in (64,128,273):
    for mf in (lzma.MF_BT4,lzma.MF_BT3,lzma.MF_BT2):
        f=[{'id':lzma.FILTER_LZMA1,'preset':9|lzma.PRESET_EXTREME,'lc':0,'lp':2,'pb':2,'dict_size':1<<20,'nice_len':nice,'mf':mf,'depth':2000}]
        c=lzma.compress(b,format=lzma.FORMAT_RAW,filters=f)
        if best is None or len(c)<len(best): best=c
assert lzma.decompress(best,format=lzma.FORMAT_RAW,filters=[{'id':lzma.FILTER_LZMA1,'lc':0,'lp':2,'pb':2,'dict_size':1<<20}])==b
open(sys.argv[2],'wb').write(best)
