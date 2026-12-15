# ProDOS のディスク像（HDV）からファイルを取り出す: python prodos.py HDV 出力フォルダ
import sys,struct,os
def blk(d,n): return d[n*512:(n+1)*512]
def readdir(d,key):
    ents=[];b=key;first=True
    while b:
        bb=blk(d,b); nxt=struct.unpack_from('<H',bb,2)[0]
        off=4
        i=0
        while off+39<=512:
            if first and i==0: off+=39;i+=1;continue
            e=bb[off:off+39]
            st=e[0]>>4; nl=e[0]&15
            if st:
                name=e[1:1+nl].decode()
                ft=e[0x10];kp=struct.unpack_from('<H',e,0x11)[0];bu=struct.unpack_from('<H',e,0x13)[0]
                eof=e[0x15]|e[0x16]<<8|e[0x17]<<16;aux=struct.unpack_from('<H',e,0x1f)[0]
                ents.append((name,st,ft,kp,bu,eof,aux))
            off+=39;i+=1
        first=False;b=nxt
    return ents
def fileblocks(d,st,kp,eof):
    if st==1: return [kp]
    if st==2:
        ib=blk(d,kp); return [ib[i]|ib[256+i]<<8 for i in range((eof+511)//512)]
    if st==3:
        mb=blk(d,kp);out=[];n=(eof+511)//512
        for j in range(128):
            ip=mb[j]|mb[256+j]<<8
            if not ip: break
            ib=blk(d,ip)
            for i in range(256):
                if len(out)>=n: break
                out.append(ib[i]|ib[256+i]<<8)
        return out
def readfile(d,st,kp,eof):
    return b''.join(blk(d,b) if b else bytes(512) for b in fileblocks(d,st,kp,eof))[:eof]
def walk(d,key,path,cb):
    for name,st,ft,kp,bu,eof,aux in readdir(d,key):
        p=path+'/'+name
        if st==0xd: walk(d,kp,p,cb)
        else: cb(p,st,ft,kp,bu,eof,aux)
if __name__=='__main__':
    d=open(sys.argv[1],'rb').read()
    out=sys.argv[2] if len(sys.argv)>2 else None
    vh=blk(d,2); print('vol',vh[5:5+(vh[4]&15)].decode())
    def cb(p,st,ft,kp,bu,eof,aux):
        print(f'{p:40s} st{st} ft{ft:02x} aux{aux:04x} eof{eof:7d} key{kp}')
        if out:
            fp=os.path.join(out,p.strip('/'));os.makedirs(os.path.dirname(fp),exist_ok=True)
            open(fp,'wb').write(readfile(d,st,kp,eof))
    walk(d,2,'',cb)
