#include "test.h"
#include "scan_fixture.h"
#include <fcntl.h>
#include <io.h>

int main(int argc, char *argv[])
{
    dp_scan_options options; dp_scan_target target; dp_scan_backend backend; scan_fake fake;
    dp_scan_report *report=calloc(1,sizeof(*report)); char *text=malloc(DP_SCAN_EXPORT_CAPACITY); size_t length; char small[32];
    CHECK(report != NULL && text != NULL);
    scan_fixture(&options,&target,&backend,&fake);
    dp_scan_execute(&options,&target,&backend,report);
    report->cleanup_verified=true; report->end_identity_verified=true;
    report->cleanup.state=DP_SCAN_CLEANUP_CLOSED; report->cleanup.opened=report->cleanup.closed=1;
    report->before.attempted=report->after.attempted=report->before.valid=report->after.valid=true;
    report->before.property=report->after.property=49;
    for (size_t index=0; index<DP_SCAN_HEALTH_FIELDS; ++index) { report->before.fields[index].state=report->after.fields[index].state=DP_HEALTH_UNAVAILABLE; }
    report->before.fields[6].state=report->after.fields[6].state=DP_HEALTH_AVAILABLE;
    report->before.fields[7].state=report->after.fields[7].state=DP_HEALTH_AVAILABLE;
    (void)snprintf(report->before.fields[6].raw,64,"18446744073709551616");
    (void)snprintf(report->after.fields[6].raw,64,"18446744073709551617");
    (void)snprintf(report->before.fields[7].raw,64,"340282366920938463463374607431768211455");
    (void)snprintf(report->after.fields[7].raw,64,"340282366920938463463374607431768211455");
    CHECK(dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"SECRET_SECTOR")==NULL && strstr(text,"\"bytes_successfully_read\":\"8192\"")!=NULL);
    CHECK(strstr(text,"\"coverage_percent\":100")!=NULL && strstr(text,"\"logical_region_map\"")!=NULL);
    if (argc==2 && strcmp(argv[1],"--json-fixture")==0) { CHECK(_setmode(_fileno(stdout),_O_BINARY)!=-1); (void)fwrite(text,1,length,stdout); free(text);free(report);return EXIT_SUCCESS; }
    CHECK(!dp_scan_serialize(report,DP_OUTPUT_JSON,small,sizeof(small),&length) && length==0 && small[0]=='\0');
    CHECK(dp_scan_serialize(report,DP_OUTPUT_CSV,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"section,index,field,value,unit\r\n")==text && strstr(text,"SECRET_SECTOR")==NULL);
    if (argc==2 && strcmp(argv[1],"--csv-fixture")==0) { CHECK(_setmode(_fileno(stdout),_O_BINARY)!=-1); (void)fwrite(text,1,length,stdout); free(text);free(report);return EXIT_SUCCESS; }
    report->before.attempted=report->after.attempted=true; report->before.valid=report->after.valid=true;
    report->before.property=report->after.property=49;
    report->before.fields[2].state=report->after.fields[2].state=DP_HEALTH_AVAILABLE;
    (void)snprintf(report->before.fields[2].raw,64,"18446744073709551616");
    (void)snprintf(report->after.fields[2].raw,64,"18446744073709551617");
    CHECK(dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"\"comparison\":\"increased\"")!=NULL);
    report->after.property=50;
    CHECK(dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"identity_or_scope_changed")!=NULL);
    (void)snprintf(report->before.fields[1].value,64,"-0.15");
    CHECK(dp_scan_serialize(report,DP_OUTPUT_CSV,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"\"-0.15\"")!=NULL && strstr(text,"\"'-0.15\"")==NULL);
    (void)snprintf(report->target.metadata.model,sizeof(report->target.metadata.model)," =1+1");
    CHECK(dp_scan_serialize(report,DP_OUTPUT_CSV,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"\"' =1+1\"")!=NULL);
    report->after.property=49;
    (void)snprintf(report->after.fields[6].raw,64,"1");
    CHECK(dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length) && strstr(text,"decreased_reset_possible")!=NULL);
    (void)snprintf(report->after.fields[6].raw,64,"340282366920938463463374607431768211456");
    CHECK(dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length) && strstr(text,"invalid_counter_or_raw_value")!=NULL);
    report->after.fields[6].state=DP_HEALTH_NOT_REPORTED;
    CHECK(dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length) && strstr(text,"\"comparison\":\"unavailable\"")!=NULL);
    report->cleanup.state=DP_SCAN_CLEANUP_UNKNOWN;
    CHECK(dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"\"handle_cleanup_state\":\"unknown\"")!=NULL && strstr(text,"\"handles_closed\":null")!=NULL);
    CHECK(dp_scan_serialize(report,DP_OUTPUT_CSV,text,DP_SCAN_EXPORT_CAPACITY,&length));
    CHECK(strstr(text,"\"handle_cleanup_state\",\"unknown\"")!=NULL);
    report->map[0].good=UINT64_MAX;
    CHECK(!dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length));
    report->map[0].good=512;
    report->good_bytes=UINT64_MAX;
    CHECK(!dp_scan_serialize(report,DP_OUTPUT_JSON,text,DP_SCAN_EXPORT_CAPACITY,&length));
    free(text);free(report);return EXIT_SUCCESS;
}
