import sys,re,json,struct
R,B=sys.argv[1],sys.argv[2]
sys.path[:0]=['gen/stub',R+'/focus',R+'/hotpixel',R]
import focus_rows as F
BASE=F.BASE
p=F.Program('ILME-FX30','gen/fw')
def arr(txt,name):
    m=re.search(re.escape(name)+r'\[[^\]]*\]\s*=\s*\{(.*?)\n\};',txt,re.S); return re.sub(r'/\*.*?\*/','',m.group(1),flags=re.S)
t38=open(B+'/fx30_suite_v1313/fx30_og38_tables.h',encoding='utf-8',errors='replace').read()
t57=open(B+'/fx30_suite_v1313/fx30_og57_tables.h',encoding='utf-8',errors='replace').read()
def sites(body):
    out=[]
    for m in re.finditer(r'\{\s*(0x[0-9a-fA-F]+)(?:u|UL|ULL)?\s*,\s*(?:(\d+)u?\s*,)?\s*\{([^}]*)\}\s*,\s*\{([^}]*)\}',body):
        h=lambda s:bytes(int(x,16) for x in re.findall(r'0x[0-9a-fA-F]+',s))
        a,b=h(m[3]),h(m[4]); n=int(m[2]) if m[2] else 4
        out.append((int(m[1],16),a[:n],b[:n]))
    return out
def named(n): return bytes(int(x,0) for x in re.search(r"\b"+n+r"\[[^\]]*\]\s*=\s*\{([^}]*)\}",t38).group(1).replace("\n","").split(",") if x.strip())
l5=[(int(a,16),named(o)[:int(n)],named(w)[:int(n)]) for a,n,o,w in re.findall(r'\{\s*(0x[0-9a-f]+),\s*(\d+),\s*(site\d+_old),\s*(site\d+_new)',arr(t38,'l5_cp_sites'))]
assert all(len(o)==len(w) for _,o,w in l5)
l5=[(a+i,o[i:i+4],w[i:i+4]) for a,o,w in l5 for i in range(0,len(o),4) if o[i:i+4]!=w[i:i+4]]; d57=sites(arr(t57,'og57n_delta')); l16=sites(arr(t38,'l16_words')); c57=sites(arr(t57,'og57cp_words')); s16=sites(arr(t38,'s16_words'))
print('sites',len(l5),len(l16),len(s16),len(d57),len(c57))
print('regra nos modos da Sony quebrada:',[hex(m) for i,m in enumerate(p.ids) if m in p.focus and m not in p.other and p.broken(i)])
def img(*L):
    d=bytearray(p.d)
    for S in L:
        for a,o,n in S:
            if a-BASE+len(o)<=len(d):
                cur=bytes(d[a-BASE:a-BASE+len(o)]); assert cur in(o,n),(hex(a),cur.hex(),o.hex()); d[a-BASE:a-BASE+len(n)]=n
            else: print('fora do arquivo',hex(a))
    return d
res={}
for name,d in(('38',img(l5,l16,s16)),('57',img(l5,l16,s16,d57,c57))):
    r=F.records(p,d); res[name]=r
    print(name,{hex(m):len(v) for m,v in r.items()},{hex(m):(p.first_from_line(p.ids.index(m),d),p.stream(p.ids.index(m),d),p.first(p.ids.index(m)),p.stream(p.ids.index(m))) for m in r})
    for m in p.ids:
        if m in(0x820,0x830,0x880,0x890,0x8c0,0x8d0): print('  modo',hex(m),'muda' if m in r else 'intocado')
print('3.8K == 5.7K:',res['38']==res['57'])
al={}
for r in res['38'].values():
    for a,v in r.items(): assert al.setdefault(a,v)==v
other={a for a,_,n in l5+l16+s16+d57+c57}
print('palavras',len(al),'mudam',sum(o!=n for o,n in al.values()),'sobre nossos sites',[hex(a) for a in al if any(x<=a<x+len(n) for x,_,n in l5+l16+s16+d57+c57)][:8])
json.dump({'words':[[a,o.hex(),n.hex(),p.d[a-BASE:a-BASE+4].hex()] for a,(o,n) in sorted(al.items())],'guards':[[a,b.hex()] for m in res['38'] for a,b in F.guards(p,m,{a:1 for a in al},img(l5,l16,s16))]},open('gen/zafrec.json','w'))
