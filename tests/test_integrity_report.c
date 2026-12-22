#include "test.h"
#include "verify_fixture.h"
#include <fcntl.h>
#include <io.h>
int main(int argc,char *argv[])
{
    dp_verify_options o; dp_verify_backend b; verify_fake v;
    dp_verify_report *r=calloc(1,sizeof(*r)); char *text=malloc(DP_VERIFY_EXPORT_CAPACITY); size_t length=0;
    CHECK(r!=NULL && text!=NULL); verify_fixture(&o,&b,&v); o.seed=UINT64_MAX; o.no_health=false;
    v.scenario=VF_RECOVER; o.rereads=2; o.max_rereads=1; dp_verify_execute(&o,&b,r);
    CHECK(r->outcome==DP_VERIFY_MISMATCH && r->exit_code==7 && r->matching==4095);
    (void)snprintf(r->target.disk.model,256,"  =model,\"quoted\"");
    dp_output_format format=argc==2 && strcmp(argv[1],"--csv-fixture")==0 ? DP_OUTPUT_CSV : DP_OUTPUT_JSON;
    CHECK(dp_verify_serialize(r,format,text,DP_VERIFY_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"18446744073709551615")!=NULL && strstr(text,"18446744073709551616")!=NULL);
    if (argc==2) { CHECK(_setmode(_fileno(stdout),_O_BINARY)!=-1 && fwrite(text,1,length,stdout)==length); free(text); free(r); return EXIT_SUCCESS; }
    char small[16]; CHECK(!dp_verify_serialize(r,DP_OUTPUT_JSON,small,sizeof(small),&length) && length==0 && small[0]==0);
    CHECK(dp_verify_serialize(r,DP_OUTPUT_CSV,text,DP_VERIFY_EXPORT_CAPACITY,&length) && strstr(text,"\"'  =model,")!=NULL);
    r->record_count=DP_VERIFY_MAX_RECORDS+1; CHECK(!dp_verify_serialize(r,DP_OUTPUT_JSON,text,DP_VERIFY_EXPORT_CAPACITY,&length));
    r->record_count=1; r->records[0].sample_count=DP_VERIFY_SAMPLES+1; CHECK(!dp_verify_serialize(r,DP_OUTPUT_JSON,text,DP_VERIFY_EXPORT_CAPACITY,&length));
    r->records[0].sample_count=1; r->compared=UINT64_MAX; CHECK(!dp_verify_serialize(r,DP_OUTPUT_JSON,text,DP_VERIFY_EXPORT_CAPACITY,&length));
    free(text); free(r); return EXIT_SUCCESS;
}
