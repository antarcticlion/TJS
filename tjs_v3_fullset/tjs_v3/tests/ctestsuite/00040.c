int helper_add(int x, int y) {
    int t = x * 2;
    return t + y;
}
int spill40(int base) {
    int v00=base+0,  v01=base+1,  v02=base+2,  v03=base+3,  v04=base+4;
    int v05=base+5,  v06=base+6,  v07=base+7,  v08=base+8,  v09=base+9;
    int v10=base+10, v11=base+11, v12=base+12, v13=base+13, v14=base+14;
    int v15=base+15, v16=base+16, v17=base+17, v18=base+18, v19=base+19;
    int v20=base+20, v21=base+21, v22=base+22, v23=base+23, v24=base+24;
    int v25=base+25, v26=base+26, v27=base+27, v28=base+28, v29=base+29;
    int v30=base+30, v31=base+31, v32=base+32, v33=base+33, v34=base+34;
    int v35=base+35, v36=base+36, v37=base+37, v38=base+38, v39=base+39;
    int s = v00+v01+v02+v03+v04+v05+v06+v07+v08+v09 +
            v10+v11+v12+v13+v14+v15+v16+v17+v18+v19 +
            v20+v21+v22+v23+v24+v25+v26+v27+v28+v29 +
            v30+v31+v32+v33+v34+v35+v36+v37+v38+v39;
    return helper_add(s, v39);
}
int main(void) {
    /* s = 40*1 + 39*40/2 = 40 + 780 = 820; v39 = 40; helper_add(820, 40) = 1680 */
    if (spill40(1) != 1680) return 1;
    return 0;
}
