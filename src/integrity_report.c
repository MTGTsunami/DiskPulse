#include "integrity.h"
#include "utils.h"
#include <float.h>
#include <inttypes.h>
#include <stdarg.h>
#include <string.h>

static const char *limitations="Verification covers only the newly owned test-file contents; file offsets are not NAND addresses or physical LBAs. "
    "FTL, wear leveling, overprovisioning, caches and background filesystem I/O limit physical coverage and attribution. "
    "Matching data does not prove every NAND cell is healthy or guarantee future reliability or power-loss persistence. "
    "Mismatches may originate in RAM, CPU, PCIe, drivers, controller, firmware or NAND; this test cannot localize the component. "
    "Application data-write accounting excludes filesystem metadata, OS/background activity and SSD write amplification. "
    "Unbuffered I/O and a successful flush cannot independently prove sudden-power-loss persistence. "
    "Latency includes synchronous transfer validation and positioning; phase time includes generation/comparison/monitoring within each phase. "
    "Percentiles are bounded log2 histogram upper estimates, at most 1.5625% bin width plus QPC quantization. "
    "First I/O error or mismatching block stops primary work; rereads cannot clear the original mismatch. "
    "Driver/output stalls may delay cancellation and thermal checks. No cryptographic authentication, secure erase or recovery assessment is provided.";
typedef struct writer { char *data; size_t size,used,depth,index; bool failed,json,first[8]; const char *section; } writer;
static void put(writer *w,const char *format,...)
{
    va_list args; int count; if (w->failed) { return; }
    va_start(args,format); count=vsnprintf(w->data+w->used,w->size-w->used,format,args); va_end(args);
    if (count<0 || (size_t)count>=w->size-w->used) { w->failed=true; return; } w->used+=(size_t)count;
}
static bool decimal(const char *s)
{
    if (*s=='-') { ++s; } if (*s<'0' || *s>'9') { return false; }
    while (*s>='0' && *s<='9') { ++s; }
    if (*s=='.') { ++s; if (*s<'0' || *s>'9') { return false; } while (*s>='0' && *s<='9') { ++s; } }
    return *s==0;
}
static void quote(writer *w,const char *s,bool numeric)
{
    if (s==NULL) { put(w,w->json ? "null" : "\"\""); return; }
    put(w,"\"");
    if (!w->json && !numeric) { const char *first=s; while (*first==' ') { ++first; }
        if (*first && strchr("=+-@\t\r\n",*first)!=NULL && !decimal(s)) { put(w,"'"); } }
    for (const unsigned char *p=(const unsigned char*)s; *p; ++p) {
        if (w->json) {
            if (*p=='"' || *p=='\\') { put(w,"\\%c",(int)*p); }
            else if (*p<32) { put(w,"\\u%04x",(unsigned int)*p); } else { put(w,"%c",(int)*p); }
        } else { if (*p=='"') { put(w,"\""); } put(w,"%c",(int)*p); }
    }
    put(w,"\"");
}
static void prefix(writer *w,const char *key)
{
    if (w->depth) { if (!w->first[w->depth-1]) { put(w,","); } w->first[w->depth-1]=false; }
    if (key) { quote(w,key,false); put(w,":"); }
}
static void begin(writer *w,const char *key,char symbol)
{ if (w->json) { if (w->depth==8) { w->failed=true; return; } prefix(w,key); put(w,"%c",symbol); w->first[w->depth++]=true; } }
static void end(writer *w,char symbol) { if (w->json && w->depth) { --w->depth; put(w,"%c",symbol); } }
static void field(writer *w,const char *key,const char *value,const char *unit,bool numeric)
{
    if (w->json) { prefix(w,key); if (numeric && value) { put(w,"%s",value); } else { quote(w,value,false); } }
    else { quote(w,w->section,false); put(w,",%zu,",w->index); quote(w,key,false); put(w,","); quote(w,value,numeric); put(w,","); quote(w,unit,false); put(w,"\r\n"); }
}
static void number(writer *w,const char *key,uint64_t value,const char *unit)
{ char text[32]; (void)snprintf(text,32,"%" PRIu64,value); field(w,key,text,unit,false); }
static void optional(writer *w,const char *key,uint64_t value,const char *unit,bool valid)
{ if (valid) { number(w,key,value,unit); } else { field(w,key,NULL,unit,false); } }
static void flag(writer *w,const char *key,bool value) { field(w,key,value ? "true" : "false","boolean",true); }
static void real(writer *w,const char *key,double value,const char *unit,bool valid)
{
    char text[64]; if (!valid || !(value>=-DBL_MAX && value<=DBL_MAX)) { field(w,key,NULL,unit,true); return; }
    (void)snprintf(text,64,"%.17g",value); field(w,key,text,unit,true);
}
static void wide(writer *w,const char *key,const wchar_t *value)
{
    char utf8[2560];
    if (value!=NULL && value[0] && WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value,-1,utf8,sizeof(utf8),NULL,NULL)) { field(w,key,utf8,"",false); }
    else { field(w,key,NULL,"",false); }
}
static void latency(writer *w,const char *name,const dp_scan_latency *l,uint64_t frequency)
{
    w->section=name; begin(w,name,'{'); bool valid=l->count!=0 && frequency!=0; double scale=frequency ? 1000000.0/(double)frequency : 0;
    number(w,"samples",l->count,"issued primary I/O attempts");
    real(w,"mean_us",valid ? l->sum_ticks/(double)l->count*scale : 0,"microseconds",valid);
    real(w,"min_us",(double)l->minimum*scale,"microseconds",valid); real(w,"max_us",(double)l->maximum*scale,"microseconds",valid);
    const char *names[]={"p50_upper_us","p95_upper_us","p99_upper_us","p999_upper_us"}; const unsigned int rank[]={500,950,990,999};
    for (size_t i=0; i<4; ++i) { uint64_t ticks=0; bool available=valid && dp_scan_percentile(l,rank[i],&ticks); real(w,names[i],(double)ticks*scale,"histogram upper estimate, microseconds",available); }
    end(w,'}');
}
static bool report_valid(const dp_verify_report *r)
{
    if (r==NULL || r->options.passes>DP_VERIFY_MAX_PASSES || r->options.size>DP_MAX_FILE_SIZE || r->options.max_rereads>32 ||
        r->record_count>DP_VERIFY_MAX_RECORDS || r->compared>r->writes.planned ||
        r->matching>r->compared || r->mismatched!=r->compared-r->matching || r->writes.successful>r->writes.transferred ||
        r->writes.transferred>r->writes.attempted || r->writes.attempted>r->writes.reserved || r->writes.reserved>r->writes.limit || r->writes.reserved>r->writes.planned ||
        r->attempted_passes>r->options.passes || r->successful_passes>r->attempted_passes || r->failed_passes!=r->attempted_passes-r->successful_passes ||
        r->skipped_passes!=r->options.passes-r->attempted_passes || r->exit_code!=dp_verify_exit(r->outcome)) { return false; }
    uint64_t compared=0,matching=0,mismatched=0,diagnostic_bytes=0;
    for (size_t i=0; i<r->options.passes; ++i) { const dp_verify_pass *p=&r->passes[i];
        if (p->compared>r->options.size || p->matching>p->compared || p->mismatched!=p->compared-p->matching || p->written>r->options.size ||
            p->read_complete>p->read_transferred || p->read_transferred>p->read_attempted || p->read_attempted>r->options.size || p->compared>p->read_complete ||
            !dp_u64_add(compared,p->compared,&compared) || !dp_u64_add(matching,p->matching,&matching) || !dp_u64_add(mismatched,p->mismatched,&mismatched) ||
            !dp_u64_add(diagnostic_bytes,p->reread_transferred,&diagnostic_bytes)) { return false; } }
    if (compared!=r->compared || matching!=r->matching || mismatched!=r->mismatched) { return false; }
    if (diagnostic_bytes>(uint64_t)r->options.max_rereads*r->options.block_size) { return false; }
    if (r->outcome==DP_VERIFY_OK && (!r->cleanup_verified || r->successful_passes!=r->options.passes || r->matching!=r->writes.planned || r->mismatched!=0 || r->invalid_transfer_count)) { return false; }
    for (size_t i=0; i<r->record_count; ++i) {
        const dp_verify_mismatch *m=&r->records[i];
        if (m->sample_count>DP_VERIFY_SAMPLES || m->pass==0 || m->pass>r->options.passes || m->block_offset>=r->options.size || m->first_offset<m->block_offset || m->first_offset>=r->options.size) { return false; }
        uint64_t span=r->options.size-m->block_offset; if (span>r->options.block_size) { span=r->options.block_size; }
        if (m->bytes==0 || m->bytes>span || m->bits>m->bytes*8) { return false; }
        for (size_t j=0; j<m->sample_count; ++j) { if (m->samples[j].offset<m->block_offset || m->samples[j].offset-m->block_offset>=span) { return false; } }
    }
    return true;
}
bool dp_verify_serialize(const dp_verify_report *r,dp_output_format format,char *buffer,size_t size,size_t *length)
{
    writer w={0};
    if (buffer==NULL || size==0 || length==NULL) { return false; } *length=0; buffer[0]=0;
    if (!report_valid(r) || (format!=DP_OUTPUT_JSON && format!=DP_OUTPUT_CSV)) { return false; }
    w.data=buffer; w.size=size; w.json=format==DP_OUTPUT_JSON; w.section="verify";
    if (!w.json) { put(&w,"section,index,field,value,unit\r\n"); }
    begin(&w,NULL,'{'); field(&w,"version",DP_VERSION,"",false); field(&w,"mode","verify","",false);
    field(&w,"outcome",dp_verify_outcome_name(r->outcome),"",false); field(&w,"primary_outcome",dp_verify_outcome_name(r->primary_outcome),"",false);
    field(&w,"secondary_outcome",r->secondary_outcome==DP_VERIFY_SKIPPED ? NULL : dp_verify_outcome_name(r->secondary_outcome),"original failure preserved",false);
    number(&w,"secondary_windows_error",r->secondary_windows_error,"code");
    number(&w,"exit_code",(uint64_t)r->exit_code,"code"); number(&w,"windows_error",r->windows_error,"code");
    flag(&w,"success",r->outcome==DP_VERIFY_OK && r->exit_code==0); flag(&w,"cleanup_verified",r->cleanup_verified);
    flag(&w,"invalid_transfer_count",r->invalid_transfer_count); field(&w,"limitations",limitations,"",false);
    w.section="target"; begin(&w,"target",'{'); char drive[]={(char)r->options.drive,0}; field(&w,"drive",drive,"letter",false);
    wide(&w,"volume",r->target.volume); flag(&w,"nvme_identity_available",r->target.disk.metadata_available);
    optional(&w,"disk_number",r->target.disk.number,"metadata only",r->target.disk.metadata_available);
    field(&w,"model",r->target.disk.metadata_available ? r->target.disk.model : NULL,"",false);
    field(&w,"firmware",r->target.disk.metadata_available ? r->target.disk.firmware : NULL,"",false);
    field(&w,"bus",r->target.disk.metadata_available ? r->target.disk.bus : NULL,"",false);
    number(&w,"logical_sector",r->target.alignment.logical_sector,"bytes"); number(&w,"physical_sector",r->target.alignment.physical_sector,"bytes");
    number(&w,"request_alignment",r->target.alignment.request_alignment,"bytes"); end(&w,'}');
    w.section="parameters"; begin(&w,"parameters",'{'); number(&w,"file_size",r->options.size,"bytes per pass"); number(&w,"block_size",r->options.block_size,"bytes");
    number(&w,"seed",r->options.seed,"exact uint64"); number(&w,"pattern_version",DP_VERIFY_PATTERN_VERSION,"version"); flag(&w,"seed_explicit",r->options.seed_explicit);
    flag(&w,"confirmed",r->options.confirmed); flag(&w,"write_through",r->options.write_through); number(&w,"requested_passes",r->options.passes,"count");
    number(&w,"rereads_per_mismatch",r->options.rereads,"maximum"); number(&w,"max_rereads",r->options.max_rereads,"suite maximum");
    number(&w,"io_error_circuit_breaker",1,"first I/O error stops"); flag(&w,"health_snapshots_enabled",!r->options.no_health);
    optional(&w,"temperature_limit_celsius",r->options.temperature_limit,"Celsius",r->options.temperature_limit!=0);
    optional(&w,"temperature_interval_seconds",r->options.temperature_interval,"seconds",r->options.temperature_limit!=0); end(&w,'}');
    w.section="write_ledger"; begin(&w,"write_ledger",'{'); number(&w,"budget",r->writes.limit,"bytes"); number(&w,"planned",r->writes.planned,"bytes");
    number(&w,"reserved",r->writes.reserved,"bytes; never refunded"); number(&w,"attempted",r->writes.attempted,"issued request bytes");
    number(&w,"reported_transferred",r->writes.transferred,"valid returned bytes, includes failed/partial writes"); number(&w,"successful",r->writes.successful,"complete successful write bytes"); end(&w,'}');
    w.section="totals"; begin(&w,"totals",'{'); number(&w,"attempted_passes",r->attempted_passes,"count"); number(&w,"completed_passes",r->completed_passes,"fully compared passes");
    uint64_t read_attempted=0,read_transferred=0,read_complete=0,diagnostic_bytes=0;
    for (size_t i=0; i<r->options.passes; ++i) { read_attempted+=r->passes[i].read_attempted; read_transferred+=r->passes[i].read_transferred; read_complete+=r->passes[i].read_complete; diagnostic_bytes+=r->passes[i].reread_transferred; }
    number(&w,"read_attempted_bytes",read_attempted,"primary bytes"); number(&w,"read_transferred_bytes",read_transferred,"primary bytes"); number(&w,"successfully_read_bytes",read_complete,"complete primary reads");
    number(&w,"diagnostic_read_transferred_bytes",diagnostic_bytes,"excluded from verified bytes");
    number(&w,"successful_passes",r->successful_passes,"matched and cleaned"); number(&w,"failed_passes",r->failed_passes,"attempted non-successes"); number(&w,"skipped_passes",r->skipped_passes,"count");
    number(&w,"compared_bytes",r->compared,"primary reads only"); number(&w,"matching_bytes",r->matching,"bytes"); number(&w,"mismatched_bytes",r->mismatched,"bytes");
    number(&w,"mismatched_blocks",r->mismatch_blocks,"count"); number(&w,"unverified_bytes",r->writes.planned-r->compared,"requested scope not compared");
    optional(&w,"first_mismatch_offset",r->first_mismatch,"file-relative bytes",r->has_mismatch); number(&w,"dropped_mismatch_records",r->dropped_records,"count");
    number(&w,"qpc_frequency",r->frequency,"ticks/s"); end(&w,'}');
    begin(&w,"passes",'[');
    for (size_t i=0; i<r->options.passes; ++i) {
        const dp_verify_pass *p=&r->passes[i]; w.index=i; w.section="passes"; begin(&w,NULL,'{'); number(&w,"pass",i+1,"number");
        field(&w,"outcome",dp_verify_outcome_name(p->outcome),"",false); number(&w,"windows_error",p->windows_error,"code");
        flag(&w,"attempted",p->attempted); flag(&w,"file_created",p->created); flag(&w,"flush_attempted",p->flush_attempted); flag(&w,"flush_succeeded",p->flushed);
        flag(&w,"reopen_attempted",p->reopen_attempted); flag(&w,"readonly_reopen_succeeded",p->reopened);
        flag(&w,"cleanup_verified",p->cleanup_verified); number(&w,"cleanup_error",p->cleanup_error,"code");
        wide(&w,"owned_path_if_cleanup_unverified",p->created && !p->cleanup_verified ? p->temporary_path : NULL);
        number(&w,"write_reserved",p->write_reserved,"bytes"); number(&w,"write_attempted",p->write_attempted,"bytes"); number(&w,"write_transferred",p->write_transferred,"bytes"); number(&w,"successfully_written",p->written,"bytes");
        number(&w,"read_attempted",p->read_attempted,"primary bytes"); number(&w,"read_transferred",p->read_transferred,"primary bytes; includes partial reads");
        number(&w,"successfully_read",p->read_complete,"complete primary reads; contents may mismatch");
        number(&w,"compared",p->compared,"bytes"); number(&w,"matching",p->matching,"bytes"); number(&w,"mismatched",p->mismatched,"bytes");
        number(&w,"unverified",r->options.size-p->compared,"bytes"); number(&w,"mismatched_blocks",p->mismatch_blocks,"count"); optional(&w,"first_mismatch_offset",p->first_mismatch,"file-relative bytes",p->has_mismatch);
        number(&w,"reread_requests",p->reread_requests,"issued"); number(&w,"reread_transferred",p->reread_transferred,"bytes"); number(&w,"reread_matching",p->reread_matching,"diagnostic bytes only");
        number(&w,"reread_mismatched",p->reread_mismatched,"diagnostic bytes only"); number(&w,"reread_errors",p->reread_errors,"count");
        field(&w,"reread_stop",dp_verify_outcome_name(p->reread_stop),"original mismatch remains",false); number(&w,"reread_error",p->reread_error,"code");
        real(&w,"write_seconds",p->write_seconds,"write loop including generation/monitoring",p->attempted); real(&w,"read_seconds",p->read_seconds,"read loop including comparison/diagnosis/monitoring",p->reopened);
        real(&w,"flush_seconds",p->flush_seconds,"observed flush step",p->flush_attempted);
        real(&w,"generation_seconds",p->generation_seconds,"both phases",p->attempted); real(&w,"comparison_seconds",p->comparison_seconds,"primary comparisons",p->reopened);
        real(&w,"write_mb_per_second",p->write_seconds>0 ? (double)p->written/p->write_seconds/1000000.0 : 0,"decimal MB/s; successful writes",p->write_seconds>0);
        real(&w,"write_mib_per_second",p->write_seconds>0 ? (double)p->written/p->write_seconds/1048576.0 : 0,"binary MiB/s",p->write_seconds>0);
        real(&w,"read_mb_per_second",p->read_seconds>0 ? (double)p->read_transferred/p->read_seconds/1000000.0 : 0,"decimal MB/s; primary returned bytes",p->read_seconds>0);
        real(&w,"read_mib_per_second",p->read_seconds>0 ? (double)p->read_transferred/p->read_seconds/1048576.0 : 0,"binary MiB/s",p->read_seconds>0);
        latency(&w,"write_latency",&p->write_latency,r->frequency); latency(&w,"read_latency",&p->read_latency,r->frequency); end(&w,'}');
    }
    end(&w,']'); begin(&w,"mismatch_records",'[');
    for (size_t i=0; i<r->record_count; ++i) {
        const dp_verify_mismatch *m=&r->records[i]; w.section="mismatch_records"; w.index=i; begin(&w,NULL,'{');
        number(&w,"pass",m->pass,"number"); number(&w,"block_offset",m->block_offset,"file-relative bytes"); number(&w,"first_offset",m->first_offset,"file-relative bytes");
        number(&w,"mismatched_bytes",m->bytes,"count"); number(&w,"bit_differences",m->bits,"count"); begin(&w,"samples",'[');
        for (size_t j=0; j<m->sample_count; ++j) {
            w.section="mismatch_samples"; w.index=i*DP_VERIFY_SAMPLES+j; begin(&w,NULL,'{');
            number(&w,"record",i,"index"); number(&w,"pass",m->pass,"number"); number(&w,"offset",m->samples[j].offset,"file-relative bytes");
            number(&w,"expected",m->samples[j].expected,"byte"); number(&w,"observed",m->samples[j].observed,"byte"); end(&w,'}');
        } end(&w,']'); end(&w,'}');
    } end(&w,']');
    w.section="temperature"; w.index=0; begin(&w,"temperature",'{'); number(&w,"polls",r->temperature_polls,"count"); number(&w,"valid_samples",r->temperature_valid_samples,"count");
    field(&w,"last_state",r->temperature_polls ? dp_health_state_name(r->temperature.state) : "not_attempted","",false);
    optional(&w,"last_kelvin_raw",r->temperature.kelvin,"Kelvin",r->temperature.value_reported);
    real(&w,"last_celsius",(double)r->temperature.kelvin-273.15,"Celsius",dp_health_temperature_valid(&r->temperature));
    real(&w,"maximum_celsius",(double)r->maximum_kelvin-273.15,"Celsius",r->temperature_valid_samples!=0);
    number(&w,"windows_error",r->temperature.windows_error,"code"); number(&w,"cleanup_error",r->temperature.cleanup_error,"code"); flag(&w,"identity_verified",r->temperature.identity_verified); end(&w,'}');
    w.section="health"; begin(&w,"health",'{'); flag(&w,"before_attempted",r->before.attempted); flag(&w,"after_attempted",r->after.attempted);
    number(&w,"before_error",r->before.error,"code"); number(&w,"after_error",r->after.error,"code");
    number(&w,"before_cleanup_error",r->before_health_cleanup_error,"code"); number(&w,"after_cleanup_error",r->after_health_cleanup_error,"code");
    number(&w,"before_property",r->before.property,"scope"); number(&w,"after_property",r->after.property,"scope");
    field(&w,"before_state",r->before.attempted ? dp_health_state_name(r->before.state) : "not_attempted","",false);
    field(&w,"after_state",r->after.attempted ? dp_health_state_name(r->after.state) : "not_attempted","",false);
    field(&w,"before_model",r->before.model[0] ? r->before.model : NULL,"",false); field(&w,"after_model",r->after.model[0] ? r->after.model : NULL,"",false);
    field(&w,"before_firmware",r->before.firmware[0] ? r->before.firmware : NULL,"",false); field(&w,"after_firmware",r->after.firmware[0] ? r->after.firmware : NULL,"",false);
    begin(&w,"fields",'[');
    for (size_t i=0; i<DP_SCAN_HEALTH_FIELDS; ++i) {
        w.section="health_fields"; w.index=i; begin(&w,NULL,'{'); const dp_health_field *a=&r->before.fields[i],*b=&r->after.fields[i];
        field(&w,"name",dp_snapshot_field_name(i),"",false); field(&w,"unit",a->unit ? a->unit : b->unit,"",false);
        field(&w,"before_state",r->before.attempted ? dp_health_state_name(a->state) : "not_attempted","",false);
        field(&w,"after_state",r->after.attempted ? dp_health_state_name(b->state) : "not_attempted","",false);
        field(&w,"before_raw",a->raw[0] ? a->raw : NULL,"exact decimal string",false); field(&w,"after_raw",b->raw[0] ? b->raw : NULL,"exact decimal string",false);
        field(&w,"before_value",a->value[0] ? a->value : NULL,a->unit ? a->unit : "",false); field(&w,"after_value",b->value[0] ? b->value : NULL,b->unit ? b->unit : "",false);
        field(&w,"comparison",dp_snapshot_comparison(&r->before,&r->after,r->target.disk.metadata_available,i),"correlation, not causation",false); end(&w,'}');
    } end(&w,']'); end(&w,'}'); end(&w,'}'); if (w.json) { put(&w,"\n"); }
    if (w.failed) { buffer[0]=0; return false; } *length=w.used; return true;
}
static void print_latency(FILE *stream,const char *name,const dp_scan_latency *l,uint64_t frequency)
{
    if (!l->count || !frequency) { (void)fprintf(stream,"  %s latency: unavailable\n",name); return; }
    double scale=1000000.0/(double)frequency;
    (void)fprintf(stream,"  %s latency, %" PRIu64 " samples: mean %.3f / min %.3f / max %.3f us; ",name,l->count,l->sum_ticks/(double)l->count*scale,(double)l->minimum*scale,(double)l->maximum*scale);
    const unsigned int ranks[]={500,950,990,999}; const char *labels[]={"P50","P95","P99","P99.9"};
    for (size_t i=0; i<4; ++i) { uint64_t value; if (dp_scan_percentile(l,ranks[i],&value)) { (void)fprintf(stream,"%s upper %.3f us; ",labels[i],(double)value*scale); } }
    (void)fputc('\n',stream);
}
bool dp_verify_print(const dp_verify_report *r,FILE *stream)
{
    if (!report_valid(r)) { return false; }
    (void)fprintf(stream,"DiskPulse %s | owned-file verification | %s | exit %d | error %u\nPrimary outcome: %s\n",
        DP_VERSION,dp_verify_outcome_name(r->outcome),r->exit_code,r->windows_error,dp_verify_outcome_name(r->primary_outcome));
    if (r->secondary_outcome!=DP_VERIFY_SKIPPED) { (void)fprintf(stream,"Secondary outcome: %s (error %u); primary result retained\n",dp_verify_outcome_name(r->secondary_outcome),r->secondary_windows_error); }
    (void)fprintf(stream,"Target %c: | %s | firmware %s | bus %s\nSize %" PRIu64 " bytes; block %u; seed %" PRIu64 "; pattern version %u\n",
        (char)r->options.drive,r->target.disk.metadata_available ? r->target.disk.model : "identity unavailable",r->target.disk.firmware,r->target.disk.bus,
        r->options.size,r->options.block_size,r->options.seed,DP_VERIFY_PATTERN_VERSION);
    (void)fprintf(stream,"Passes requested/attempted/completed/successful/failed/skipped: %u/%u/%u/%u/%u/%u\nWrite bytes budget/planned/reserved/attempted/transferred/successful: %" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64 "\n",
        r->options.passes,r->attempted_passes,r->completed_passes,r->successful_passes,r->failed_passes,r->skipped_passes,
        r->writes.limit,r->writes.planned,r->writes.reserved,r->writes.attempted,r->writes.transferred,r->writes.successful);
    (void)fprintf(stream,"Compared/matching/mismatched/unverified bytes: %" PRIu64 "/%" PRIu64 "/%" PRIu64 "/%" PRIu64 "; mismatched blocks %" PRIu64 "\n",
        r->compared,r->matching,r->mismatched,r->writes.planned-r->compared,r->mismatch_blocks);
    if (r->has_mismatch) { (void)fprintf(stream,"First mismatch: file-relative byte %" PRIu64 "\n",r->first_mismatch); }
    for (size_t i=0; i<r->options.passes; ++i) {
        const dp_verify_pass *p=&r->passes[i];
        (void)fprintf(stream,"Pass %zu: %s; written %" PRIu64 "; read attempted/transferred/complete %" PRIu64 "/%" PRIu64 "/%" PRIu64 "; compared %" PRIu64 "; matching %" PRIu64 "; cleanup %s (error %u)\n",
            i+1,dp_verify_outcome_name(p->outcome),p->written,p->read_attempted,p->read_transferred,p->read_complete,p->compared,p->matching,
            !p->attempted ? "not needed" : (p->cleanup_verified ? "verified" : "failed"),p->cleanup_error);
        if (!p->attempted) { continue; }
        (void)fprintf(stream,"  Write/read/flush/generate/compare time: %.6f/%.6f/%.6f/%.6f/%.6f s; flush %s; readonly reopen %s\n",
            p->write_seconds,p->read_seconds,p->flush_seconds,p->generation_seconds,p->comparison_seconds,p->flushed ? "ok" : "not completed",p->reopened ? "ok" : "not completed");
        if (p->write_seconds>0 && p->write_attempted) { (void)fprintf(stream,"  Write throughput: %.3f MB/s; %.3f MiB/s\n",(double)p->written/p->write_seconds/1000000.0,(double)p->written/p->write_seconds/1048576.0); }
        else { (void)fprintf(stream,"  Write throughput: unavailable\n"); }
        if (p->read_seconds>0 && p->read_attempted) { (void)fprintf(stream,"  Read throughput: %.3f MB/s; %.3f MiB/s\n",(double)p->read_transferred/p->read_seconds/1000000.0,(double)p->read_transferred/p->read_seconds/1048576.0); }
        else { (void)fprintf(stream,"  Read throughput: unavailable\n"); }
        print_latency(stream,"Write",&p->write_latency,r->frequency); print_latency(stream,"Read",&p->read_latency,r->frequency);
        (void)fprintf(stream,"  Diagnostic rereads %" PRIu64 "; returned/matched/mismatched %" PRIu64 "/%" PRIu64 "/%" PRIu64 "; errors %" PRIu64 "; original mismatch preserved\n",p->reread_requests,p->reread_transferred,p->reread_matching,p->reread_mismatched,p->reread_errors);
    }
    for (size_t i=0; i<r->record_count; ++i) { const dp_verify_mismatch *m=&r->records[i];
        (void)fprintf(stream,"Mismatch pass %u block %" PRIu64 ", first byte %" PRIu64 ", bytes %" PRIu64 ", bit differences %" PRIu64 "\n",m->pass,m->block_offset,m->first_offset,m->bytes,m->bits);
        for (size_t j=0; j<m->sample_count; ++j) { (void)fprintf(stream,"  byte %" PRIu64 ": expected %02x, observed %02x\n",m->samples[j].offset,(unsigned int)m->samples[j].expected,(unsigned int)m->samples[j].observed); }
    }
    (void)fprintf(stream,"Dropped mismatch records: %" PRIu64 "; temperature polls/valid: %" PRIu64 "/%" PRIu64 "; state %s (error %u)\n",
        r->dropped_records,r->temperature_polls,r->temperature_valid_samples,r->temperature_polls ? dp_health_state_name(r->temperature.state) : "not attempted",r->temperature.windows_error);
    if (r->temperature_valid_samples) { (void)fprintf(stream,"Maximum temperature: %.2f C\n",(double)r->maximum_kelvin-273.15); }
    (void)fprintf(stream,"SMART before/after: %s/%s; errors %u/%u; cleanup errors %u/%u\n",r->before.attempted ? dp_health_state_name(r->before.state) : "not attempted",
        r->after.attempted ? dp_health_state_name(r->after.state) : "not attempted",r->before.error,r->after.error,r->before_health_cleanup_error,r->after_health_cleanup_error);
    for (size_t i=0; i<DP_SCAN_HEALTH_FIELDS; ++i) {
        (void)fprintf(stream,"SMART %s raw %s -> %s; values %s -> %s %s; %s\n",dp_snapshot_field_name(i),r->before.fields[i].raw[0] ? r->before.fields[i].raw : "unavailable",
            r->after.fields[i].raw[0] ? r->after.fields[i].raw : "unavailable",r->before.fields[i].value[0] ? r->before.fields[i].value : "unavailable",
            r->after.fields[i].value[0] ? r->after.fields[i].value : "unavailable",r->before.fields[i].unit ? r->before.fields[i].unit : "",
            dp_snapshot_comparison(&r->before,&r->after,r->target.disk.metadata_available,i));
    }
    (void)fprintf(stream,"Cleanup: %s. Limitations: %s\n",r->cleanup_verified ? "verified" : "failed",limitations);
    return fflush(stream)==0 && !ferror(stream);
}
