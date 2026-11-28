#include <glib.h>
#include <nocturne/present.h>
#include <string.h>

/* The stock POSIX host presents a whole frame through many small writes and
 * clears the viewport first. For animation, collect that same SDK output and
 * present it in a single write. The addressed rows already cover the viewport.
 * This is a link-time adapter for the Linux app's statically linked SDK. */
NtResult __real_nt_ansi_present(void *,const NtFrame *,NtTimeUs);
static NtResult append(void *context,NtByteView slice){
    GString *frame=context;
    if(slice.count)g_string_append_len(frame,slice.data,slice.count);
    return NT_RESULT_OK;
}
NtResult __wrap_nt_ansi_present(void *context,const NtFrame *frame,NtTimeUs now){
    NtAnsiPresenter *output=context;
    if(!output||!output->capabilities.interactive)return __real_nt_ansi_present(context,frame,now);
    GString *packet=g_string_sized_new(32768);
    NtAnsiPresenter buffered=*output;buffered.write=append;buffered.write_context=packet;
    NtResult result=__real_nt_ansi_present(&buffered,frame,now);
    if(result==NT_RESULT_OK){
        static const char reset_clear[]="\033[0m\033[2J";
        if(g_str_has_prefix(packet->str,reset_clear))g_string_erase(packet,4,sizeof reset_clear-1-4);
        g_string_prepend(packet,"\033[?2026h");
        g_string_append(packet,"\033[?2026l");
        result=output->write(output->write_context,(NtByteView){packet->str,packet->len});
    }
    g_string_free(packet,true);return result;
}
