#!/usr/bin/env python3
# flat_replay.py <skeleton> [tokens]: glsl_flatten's stack analysis (runtime/nvn/maxwell/translate.c) replayed offline on
# one shader's control tokens and jump tables, as LARECOMP_SHADER_FLAT_LOG=2 prints them for a shader that keeps the
# state machine: grep "^\[flat-skel\] " play.log, cut that prefix, one shader's lines between "begin" and "end" (not
# those two). Prints errors (empty pops, pops below a floor, merges that fail) and where paths of other stack depths
# meet, so a failure can be traced without a game run per idea. Mirrors the C: sets of addresses, floors, the unwinding
# of a BRK / SYNC (the oldest entries kept), back edges and run-time joins.
import sys,collections
T={};order=[]
for l in open(sys.argv[1]):
    p=l.split()
    k=int(p[0]); T[k]=(p[1],int(p[2]),p[3]=='1',[int(x[1:]) for x in p[4:]]); order.append(k)
lab={a:k for k,(kk,a,g,t) in T.items() if kk=='LAB'}
nxt={order[i]:order[i+1] if i+1<len(order) else None for i in range(len(order))}
# state: dict ssy, pbk (top-first tuples of frozensets), ssyd, pbkd (aux), sfl, pfl
def mk(ssy=(),pbk=(),ssyd=(),pbkd=(),sfl=0,pfl=0): return (ssy,pbk,ssyd,pbkd,sfl,pfl)
def merge(a,b):
    ns=min(len(a[0]),len(b[0])); np_=min(len(a[1]),len(b[1])); res=[None]*6
    for x in range(2):
        va,vb=a[x],b[x]; xa,xb=a[2+x],b[2+x]; n=ns if x==0 else np_; other=np_ if x==0 else ns
        v=[];xx=[]
        for i in range(n):
            x1=min(xa[i+len(va)-n],other); x2=min(xb[i+len(vb)-n],other)
            if x1!=x2: return None,('aux',x,i,x1,x2)
            v.append(va[i+len(va)-n]|vb[i+len(vb)-n]); xx.append(x1)
        f=max(a[4+x],b[4+x]);
        if len(va)!=len(vb): f=n
        res[x]=tuple(v);res[2+x]=tuple(xx);res[4+x]=min(f,n)
    return tuple(res),None
fmt=lambda st:'ssy['+','.join('/'.join(map(str,sorted(x))) for x in st[0])+f'] pbk['+','.join('/'.join(map(str,sorted(x))) for x in st[1])+f'] fl {st[4]}/{st[5]}'
S={};came=collections.defaultdict(set);W=[(order[0],mk(),-1)];errs=[];events=[];steps=0
while W and steps<100000:
    k,st,frm=W.pop()
    while k is not None:
        steps+=1; came[k].add(frm)
        if k in S:
            m,why=merge(S[k],st)
            if m is None: errs.append(('merge fail',k,frm,why)); break
            if m==S[k]: break
            if (m[4],m[5])!=(S[k][4],S[k][5]) or len(m[0])!=len(S[k][0]) or len(m[1])!=len(S[k][1]): events.append((k,frm,fmt(S[k]),fmt(st),fmt(m)))
            S[k]=m; st=m
        else: S[k]=st
        kk,a,g,tg=T[k]; ssy,pbk,ssyd,pbkd,sfl,pfl=st
        if kk=='PSSY': st=((frozenset([a]),)+ssy,pbk,(len(pbk),)+ssyd,pbkd,sfl,pfl)
        elif kk=='PPBK': st=(ssy,(frozenset([a]),)+pbk,ssyd,(len(ssy),)+pbkd,sfl,pfl)
        elif kk in('SYNC','BRK','BRA'):
            if kk=='BRA': tos=[a];nx=st
            else:
                stack=ssy if kk=='SYNC' else pbk; fl=sfl if kk=='SYNC' else pfl
                if not stack: errs.append(('empty '+kk,k,frm,fmt(st))); break
                if len(stack)<=fl: errs.append(('floor '+kk,k,frm,fmt(st))); break
                tos=sorted(stack[0])
                if kk=='SYNC':
                    keep=ssyd[0]; npbk=pbk[len(pbk)-keep:] if len(pbk)>keep else pbk; npbkd=pbkd[len(pbkd)-keep:] if len(pbkd)>keep else pbkd
                    nx=(ssy[1:],npbk,ssyd[1:],npbkd,sfl,pfl)
                else:
                    keep=pbkd[0]; nssy=ssy[len(ssy)-keep:] if len(ssy)>keep else ssy; nssyd=ssyd[len(ssyd)-keep:] if len(ssyd)>keep else ssyd
                    nx=(nssy,pbk[1:],nssyd,pbkd[1:],sfl,pfl)
                if len(tos)>1 and kk=='BRK': errs.append(('brk set',k,tos)); break
            for to in tos:
                tk=lab.get(to)
                if tk is None: errs.append(('nolabel',k,to)); continue
                if tk<=k and tk not in S: errs.append(('back to unseen',k,to)); continue
                W.append((tk,nx,k))
            if not g: break
        elif kk=='BRX':
            for t in tg:
                if pbk and t>=min(pbk[0]): continue
                W.append((lab[t],st,k))
            if not g: break
        elif kk=='EXIT':
            if not g: break
        k=nxt[k]
print('steps',steps)
for e in errs[:6]: print('ERR',e)
print('depth-changing merges:')
for ev in events[:12]: print('  at',ev[0],'from',ev[1],'\n    seen',ev[2],'\n    now ',ev[3],'\n    ->  ',ev[4])
if len(sys.argv)>2:
    for k in map(int,sys.argv[2].split(',')): print(k,T[k][:3],fmt(S[k]) if k in S else '-','from',sorted(came[k]))
