import wave,struct,math,sys
w=wave.open(sys.argv[1]); n=w.getnframes(); r=w.getframerate(); s=struct.unpack('<%dh'%(n*2),w.readframes(n))
seg=r
print(' '.join('%.0f'%math.sqrt(sum(x*x for x in s[i*2:(i+seg)*2])/max(1,len(s[i*2:(i+seg)*2]))) for i in range(0,n,seg)))
