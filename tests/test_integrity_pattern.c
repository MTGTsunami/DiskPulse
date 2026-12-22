#include "integrity.h"
#include "test.h"
#include <string.h>
static bool matches(const unsigned char *bytes,const char *hex,size_t count)
{
    char actual[129]; if (count>64) { return false; }
    for (size_t i=0; i<count; ++i) { (void)snprintf(actual+2*i,3,"%02x",(unsigned int)bytes[i]); }
    return strcmp(actual,hex)==0;
}
int main(void)
{
    unsigned char block[8192],split[8192],other[8192];
    CHECK(dp_verify_pattern(block,32,0,0,1,1) && matches(block,"cbd3ec703d25a14ab05e3fc153eb5608accc7f5c7a4f91a6fed7e185853132ce",32));
    CHECK(dp_verify_pattern(block,32,4096,12345,3,1) && matches(block,"3baf62dfc777717797122335c3f023de645a81049f4fb841194414b25a7eb58f",32));
    CHECK(dp_verify_pattern(block,25,7,UINT64_MAX,8,1) && matches(block,"5f2f8917912919ad71180111ffe497aadaaffa6d24d699b195",25));
    CHECK(dp_verify_pattern(block,16,UINT64_C(9007199254740992),12345,1,1) && matches(block,"5081e052f695a9ea497d6188ba4105ed",16));
    CHECK(dp_verify_pattern(block,sizeof(block),0,12345,1,1));
    CHECK(dp_verify_pattern(split+4096,4096,4096,12345,1,1) && dp_verify_pattern(split,4096,0,12345,1,1) && memcmp(block,split,sizeof(block))==0);
    CHECK(dp_verify_pattern(other,sizeof(other),0,12345,2,1) && memcmp(block,other,sizeof(block))!=0 && memcmp(block,block+4096,4096)!=0);
    CHECK(!dp_verify_pattern(other,32,UINT64_MAX-15,1,1,1)); CHECK(!dp_verify_pattern(other,32,0,1,0,1)); CHECK(!dp_verify_pattern(other,32,0,1,1,2));
    dp_verify_ledger ledger={.limit=UINT64_MAX,.planned=UINT64_MAX,.reserved=UINT64_MAX-10};
    CHECK(!dp_verify_reserve(&ledger,11) && dp_verify_reserve(&ledger,10) && ledger.reserved==UINT64_MAX && !dp_verify_reserve(&ledger,1));
    dp_verify_report *r=calloc(1,sizeof(*r)); CHECK(r!=NULL); r->options.size=r->writes.planned=80*512; r->options.passes=1;
    dp_verify_pass *p=&r->passes[0];
    memset(block,0,512); memset(other,0,512); other[17]=1;
    for (unsigned int i=0; i<80; ++i) { CHECK(dp_verify_compare(r,p,1,(uint64_t)i*512,other,block,512)); }
    CHECK(r->record_count==64 && r->dropped_records==16 && r->mismatch_blocks==80 && r->mismatched==80 && r->compared==40960 && r->matching==40880);
    CHECK(r->first_mismatch==17 && r->records[0].bits==1 && r->records[0].samples[0].expected==0 && r->records[0].samples[0].observed==1);
    free(r); return EXIT_SUCCESS;
}
