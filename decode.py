import sys
R="23456789TJQKA"; Su="SHCD"
def dec(m): m=int(m); return " ".join(R[i//4]+Su[i%4] for i in range(52) if m>>i&1)
if __name__=="__main__":
    for a in sys.argv[1:]: print(a, dec(a))
