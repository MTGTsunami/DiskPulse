#include "integrity.h"
#include "utils.h"
#include <string.h>

bool dp_verify_requested(int argc, const wchar_t *const argv[])
{
    if (argc<2 || argc>64 || argv==NULL) { return false; }
    for (int i=1; i<argc; ++i) { if (argv[i]!=NULL && wcscmp(argv[i],L"--verify")==0) { return true; } }
    return false;
}
bool dp_verify_plan(const dp_verify_options *o, uint64_t *planned)
{
    return o!=NULL && planned!=NULL && o->drive>=L'A' && o->drive<=L'Z' && o->size>=512 && o->size<=DP_MAX_FILE_SIZE && o->size%512==0 &&
        dp_is_power_of_two(o->block_size) && o->block_size>=512 && o->block_size<=16*DP_MIB && o->passes>=1 && o->passes<=DP_VERIFY_MAX_PASSES &&
        o->rereads<=2 && o->max_rereads<=32 && o->max_write<=DP_VERIFY_MAX_PASSES*DP_MAX_FILE_SIZE &&
        (!o->temperature_limit || (o->temperature_limit>=30 && o->temperature_limit<=85 && o->temperature_interval>=1 && o->temperature_interval<=300)) &&
        (o->directory[0]==0 || dp_directory_syntax(o->directory,o->drive)) && dp_u64_multiply(o->size,o->passes,planned) && o->max_write>=*planned;
}
bool dp_verify_parse_cli(int argc, const wchar_t *const argv[], dp_verify_options *out, char *error, size_t size)
{
    static const wchar_t *names[]={L"--verify",L"--drive",L"--size",L"--max-write",L"--confirm-write",L"--block-size",L"--passes",L"--seed",
        L"--write-through",L"--json",L"--csv",L"--temperature-limit",L"--temperature-interval",L"--no-health",L"--directory",L"--rereads",L"--max-rereads"};
    bool seen[17]={false}; dp_verify_options o={0}; uint64_t planned;
    o.block_size=(uint32_t)DP_MIB; o.passes=1; o.max_rereads=16; o.temperature_interval=10;
    if (argc<2 || argc>64 || argv==NULL || out==NULL) { goto bad; }
    for (int arg=1; arg<argc; ++arg) {
        size_t option; const wchar_t *value=L""; uint64_t number=0;
        if (argv[arg]==NULL) { goto bad; }
        for (option=0; option<17 && wcscmp(argv[arg],names[option])!=0; ++option) { }
        if (option==17 || seen[option]) { goto bad; } seen[option]=true;
        if (option==1 || option==2 || option==3 || option==5 || option==6 || option==7 || option==11 || option==12 || option>=14) {
            if (++arg>=argc || argv[arg]==NULL || argv[arg][0]==0) { goto bad; } value=argv[arg];
        }
        switch (option) {
        case 1:
            o.drive=value[0]; if (o.drive>=L'a' && o.drive<=L'z') { o.drive=(wchar_t)(o.drive-L'a'+L'A'); }
            if (o.drive<L'A' || o.drive>L'Z' || (wcslen(value)!=1 && !(wcslen(value)==2 && value[1]==L':'))) { goto bad; } break;
        case 2: if (!dp_parse_size(value,&o.size)) { goto bad; } break;
        case 3: if (!dp_parse_size(value,&o.max_write)) { goto bad; } break;
        case 4: o.confirmed=true; break;
        case 5: if (!dp_parse_size(value,&number) || number>UINT32_MAX) { goto bad; } o.block_size=(uint32_t)number; break;
        case 6: if (!dp_parse_u64(value,&number) || number>DP_VERIFY_MAX_PASSES) { goto bad; } o.passes=(uint32_t)number; break;
        case 7: if (!dp_parse_u64(value,&o.seed)) { goto bad; } o.seed_explicit=true; break;
        case 8: o.write_through=true; break;
        case 9: o.output=DP_OUTPUT_JSON; break;
        case 10: o.output=DP_OUTPUT_CSV; break;
        case 11: if (!dp_parse_u64(value,&number) || number<30 || number>85) { goto bad; } o.temperature_limit=(uint32_t)number; break;
        case 12: if (!dp_parse_u64(value,&number) || number<1 || number>300) { goto bad; } o.temperature_interval=(uint32_t)number; break;
        case 13: o.no_health=true; break;
        case 14: if (wcslen(value)>=260) { goto bad; } (void)swprintf(o.directory,260,L"%ls",value); break;
        case 15: if (!dp_parse_u64(value,&number) || number>2) { goto bad; } o.rereads=(uint32_t)number; break;
        case 16: if (!dp_parse_u64(value,&number) || number>32) { goto bad; } o.max_rereads=(uint32_t)number; break;
        default: break;
        }
    }
    if (!seen[0] || !seen[1] || !seen[2] || !seen[3] || (seen[9] && seen[10]) || (seen[12] && !seen[11]) || !dp_verify_plan(&o,&planned)) { goto bad; }
    *out=o; if (error!=NULL && size) { error[0]=0; } return true;
bad:
    if (error!=NULL && size) { (void)snprintf(error,size,"Verify requires --drive LETTER, --size SIZE, --max-write BUDGET >= size*passes; --confirm-write authorizes creation. Unsupported, duplicate, incompatible or overflowing arguments rejected."); }
    return false;
}
