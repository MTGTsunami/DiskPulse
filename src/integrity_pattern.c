#include "integrity.h"
#include <string.h>

/* DiskPulse pattern v1: a counter-based, domain-separated 64-bit mixer.
 * Intentional modulo-2^64 arithmetic, explicit little-endian bytes, no rand().
 * Each 8-byte lane is independently addressable. Non-cryptographic. */
static uint64_t mix(uint64_t x)
{
    x^=x>>30; x*=UINT64_C(0xbf58476d1ce4e5b9);
    x^=x>>27; x*=UINT64_C(0x94d049bb133111eb); return x^(x>>31);
}
bool dp_verify_pattern(void *destination, size_t length, uint64_t offset, uint64_t seed, uint32_t pass, uint32_t version)
{
    unsigned char *out=destination;
    if (destination==NULL || pass==0 || version!=DP_VERIFY_PATTERN_VERSION || length>UINT64_MAX-offset) { return false; }
    uint64_t key=mix(seed^UINT64_C(0x44504c5356500001)) ^ mix((uint64_t)pass*UINT64_C(0xd1b54a32d192ed03));
    while (length) {
        uint64_t lane=offset/8, word=mix((lane*UINT64_C(0x9e3779b97f4a7c15))^key);
        unsigned int skip=(unsigned int)(offset%8);
        size_t count=8-skip; if (count>length) { count=length; }
        for (size_t i=0; i<count; ++i) { out[i]=(unsigned char)(word>>(8*(skip+(unsigned int)i))); }
        out+=count; offset+=count; length-=count;
    }
    return true;
}
bool dp_verify_reserve(dp_verify_ledger *ledger, uint64_t bytes)
{
    if (ledger==NULL || bytes==0 || ledger->reserved>ledger->limit || ledger->reserved>ledger->planned ||
        bytes>ledger->limit-ledger->reserved || bytes>ledger->planned-ledger->reserved) { return false; }
    ledger->reserved+=bytes; return true;
}
bool dp_verify_compare(dp_verify_report *r, dp_verify_pass *p, uint32_t pass, uint64_t offset,
                       const unsigned char *actual, const unsigned char *expected, size_t length)
{
    dp_verify_mismatch record={0};
    if (r==NULL || p==NULL || actual==NULL || expected==NULL || offset>r->options.size || length>r->options.size-offset ||
        p->compared>r->options.size || length>r->options.size-p->compared || r->compared>r->writes.planned || length>r->writes.planned-r->compared) { return false; }
    record.pass=pass; record.block_offset=offset;
    if (memcmp(actual,expected,length)!=0) {
        for (size_t i=0; i<length; ++i) {
            unsigned char difference=(unsigned char)(actual[i]^expected[i]);
            if (difference==0) { continue; }
            if (record.bytes==0) { record.first_offset=offset+i; }
            ++record.bytes;
            for (unsigned int bit=0; bit<8; ++bit) { record.bits+=(difference>>bit)&1U; }
            if (record.sample_count<DP_VERIFY_SAMPLES) {
                dp_verify_sample *sample=&record.samples[record.sample_count++]; sample->offset=offset+i; sample->expected=expected[i]; sample->observed=actual[i];
            }
        }
        if (!p->has_mismatch) { p->has_mismatch=true; p->first_mismatch=record.first_offset; }
        if (!r->has_mismatch) { r->has_mismatch=true; r->first_mismatch=record.first_offset; }
        ++p->mismatch_blocks; ++r->mismatch_blocks;
        if (r->record_count<DP_VERIFY_MAX_RECORDS) { r->records[r->record_count++]=record; } else { ++r->dropped_records; }
    }
    p->compared+=length; p->matching+=length-record.bytes; p->mismatched+=record.bytes;
    r->compared+=length; r->matching+=length-record.bytes; r->mismatched+=record.bytes;
    return true;
}
