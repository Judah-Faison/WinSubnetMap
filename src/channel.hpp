#pragma once
#include <sddl.h>
#include "ipc.hpp"
namespace ipc {
class Channel {
    HANDLE pipe=INVALID_HANDLE_VALUE;
    HANDLE event=nullptr;
    OVERLAPPED connect{};
    bool pending=false;
    U sequence=0;
    bool transfer(Frame& frame,bool send) {
        OVERLAPPED op{};
        op.hEvent=event;
        ResetEvent(event);
        DWORD count=0;
        BOOL ok=send?WriteFile(pipe,&frame,sizeof frame,&count,&op):
                     ReadFile(pipe,&frame,sizeof frame,&count,&op);
        if(!ok) {
            if(GetLastError()!=ERROR_IO_PENDING) return false;
            HANDLE events[]={stopEvent,event};
            if(WaitForMultipleObjects(2,events,FALSE,1500)!=WAIT_OBJECT_0+1) {
                CancelIoEx(pipe,&op);
                GetOverlappedResult(pipe,&op,&count,TRUE);
                return false;
            }
            if(!GetOverlappedResult(pipe,&op,&count,FALSE)) return false;
        }
        return count==sizeof frame;
    }
public:
    bool connected=false, broken=false;
    Channel()=default;
    Channel(const Channel&)=delete;
    ~Channel(){
        if(pipe!=INVALID_HANDLE_VALUE) {
            if(pending) {
                DWORD count;
                CancelIoEx(pipe,&connect);
                GetOverlappedResult(pipe,&connect,&count,TRUE);
            }
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
        }
        if(event) CloseHandle(event);
    }
    void listen(const std::string& sid) {
        if(sid.rfind("S-1-5-21-",0)!=0 || sid.find_first_not_of("S-0123456789")!=std::string::npos)
            throw std::runtime_error("Invalid developer SID");
        // FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, no CREATE_PIPE_INSTANCE.
        auto acl="D:P(A;;GA;;;SY)(A;;0x100083;;;"+sid+")";
        PSECURITY_DESCRIPTOR descriptor=nullptr;
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorA(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr))
            throw std::runtime_error("Invalid engine ACL");
        SECURITY_ATTRIBUTES sa{sizeof sa,descriptor,FALSE};
        pipe=CreateNamedPipeW(pipeName,PIPE_ACCESS_DUPLEX|FILE_FLAG_FIRST_PIPE_INSTANCE|FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,
            1,4096,4096,0,&sa);
        LocalFree(descriptor);
        if(pipe==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot own local engine pipe");
        event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!event) throw std::runtime_error("Cannot create pipe event");
    }
    void reset() {
        if(!connected) return;
        DisconnectNamedPipe(pipe);
        connected=false;
        broken=false;
    }
    bool poll() {
        if(connected) return true;
        if(!pending) {
            connect={};
            connect.hEvent=event;
            ResetEvent(event);
            if(ConnectNamedPipe(pipe,&connect)) return connected=true;
            auto code=GetLastError();
            if(code==ERROR_PIPE_CONNECTED) return connected=true;
            if(code!=ERROR_IO_PENDING) { DisconnectNamedPipe(pipe); return false; }
            pending=true;
        }
        if(WaitForSingleObject(event,0)!=WAIT_OBJECT_0) return false;
        pending=false;
        DWORD count=0;
        if(!GetOverlappedResult(pipe,&connect,&count,FALSE)) {
            DisconnectNamedPipe(pipe); return false;
        }
        return connected=true;
    }
    // Serialized by the session mutex once packet workers exist.
    Frame ask(Frame query) {
        Frame result{};
        query.seq=++sequence;
        if(broken || !transfer(query,true) || !transfer(result,false) ||
           result.signature!=magic || result.seq!=sequence ||
           (result.kind!=accept && result.kind!=reject)) {
            broken=true;
            throw std::runtime_error("Engine disconnected or invalid reply");
        }
        return result;
    }
};
}
