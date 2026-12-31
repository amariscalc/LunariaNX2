/* Decimal zero code points from Unicode 15.0.0 (Nd). */
static int decimal_digit(unsigned c)
{
    static const unsigned zeros[]={
        0x30,0x660,0x6f0,0x7c0,0x966,0x9e6,0xa66,0xae6,0xb66,0xbe6,
        0xc66,0xce6,0xd66,0xde6,0xe50,0xed0,0xf20,0x1040,0x1090,0x17e0,
        0x1810,0x1946,0x19d0,0x1a80,0x1a90,0x1b50,0x1bb0,0x1c40,0x1c50,0xa620,
        0xa8d0,0xa900,0xa9d0,0xa9f0,0xaa50,0xabf0,0xff10,0x104a0,0x10d30,0x11066,
        0x110f0,0x11136,0x111d0,0x112f0,0x11450,0x114d0,0x11650,0x116c0,0x11730,0x118e0,
        0x11950,0x11c50,0x11d50,0x11da0,0x11f50,0x16a60,0x16ac0,0x16b50,0x1d7ce,0x1d7d8,
        0x1d7e2,0x1d7ec,0x1d7f6,0x1e140,0x1e2f0,0x1e4f0,0x1e950,0x1fbf0,
    };
    for (unsigned i=0;i<sizeof zeros/sizeof *zeros;i++) if (c-zeros[i]<10) return c-zeros[i];
    return -1;
}
static bool parse_integer(struct dvm *vm,dvm_ref text,int radix,bool wide,union dvm_value *out)
{
    JavaUnits u={0};
    bool valid=radix>=2 && radix<=36 && java_units(dvm__obj(vm,text),&u) && u.length;
    bool neg=valid && u.data[0]=='-';
    size_t i=valid && (neg || u.data[0]=='+');
    uint64_t value=0,limit=(wide?(uint64_t)INT64_MAX:INT32_MAX)+neg;
    if (i==u.length) valid=false;
    for (;valid && i<u.length;i++) {
        unsigned c=u.data[i];
        if (c>=0xff21 && c<=0xff5a) c-=0xfee0;
        int n=(c|32)>='a' && (c|32)<='z'?(int)(c|32)-'a'+10:decimal_digit(c);
        if (n<0 || n>=radix || value>(limit-n)/radix) valid=false;
        else value=value*radix+n;
    }
    free(u.data);
    if (!valid) dvm__throw(vm,"java/lang/NumberFormatException","Invalid integer");
    else if (wide) out->j=(int64_t)(neg?0-value:value);
    else out->i=(int32_t)(neg?0-value:value);
    return true;
}
