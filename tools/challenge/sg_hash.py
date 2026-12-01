M=0xFFFFFFFF
def mix(a,b,c):
    a=(a-b-c)&M; a^=c>>13
    b=(b-c-a)&M; b^=(a<<8)&M
    c=(c-a-b)&M; c^=b>>13
    a=(a-b-c)&M; a^=c>>12
    b=(b-c-a)&M; b^=(a<<16)&M
    c=(c-a-b)&M; c^=b>>5
    a=(a-b-c)&M; a^=c>>3
    b=(b-c-a)&M; b^=(a<<10)&M
    c=(c-a-b)&M; c^=b>>15
    return a,b,c
def makehash32(k, initval=0xABCDEF00):
    if isinstance(k,str): k=k.encode()
    a=b=0x9E3779B9; c=initval; n=len(k); i=0; ln=n
    while ln>=12:
        a=(a+int.from_bytes(k[i:i+4],'little'))&M
        b=(b+int.from_bytes(k[i+4:i+8],'little'))&M
        c=(c+int.from_bytes(k[i+8:i+12],'little'))&M
        a,b,c=mix(a,b,c); i+=12; ln-=12
    c=(c+n)&M
    t=k[i:]+b'\0'*12
    a=(a+int.from_bytes(t[0:4],'little'))&M
    b=(b+int.from_bytes(t[4:8],'little'))&M
    c=(c+(int.from_bytes(t[8:11],'little')<<8))&M
    a,b,c=mix(a,b,c)
    return c
def fnv1_64(s):
    h=0xCBF29CE484222325
    for ch in s.encode(): h=((h*0x100000001B3)&0xFFFFFFFFFFFFFFFF)^ch
    return h
if __name__=='__main__':
    import sys
    for s in sys.argv[1:]: print(s,'%08X'%makehash32(s),'%016X'%fnv1_64(s))
