/* stg_twice.c - what storages say to elements opened twice, moved, opened to
 * read only, and after their parents are gone; direct and transacted. */
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
static HFILE lf; static void lg(LPSTR f, DWORD a){ char s[90]; wsprintf(s,f,a); lstrcat(s,"\r\n"); _lwrite(lf,s,lstrlen(s)); }
#define X (STGM_READWRITE|STGM_SHARE_EXCLUSIVE)
static void go(DWORD tx){ LPSTORAGE g=0,s=0,s2=0,t=0; LPSTREAM m=0,m2=0,c=0; LPLOCKBYTES lb; ULONG n; LARGE_INTEGER z={0,0}; ULARGE_INTEGER u={3,0}; STATSTG st; char b[8];
 lg("== mode %lx",tx); CreateILockBytesOnHGlobal(0,TRUE,&lb); StgCreateDocfileOnILockBytes(lb,STGM_CREATE|X|tx,0,&g);
 lg("stream %lx",g->lpVtbl->CreateStream(g,"A",X,0,0,&m)); lg("again %lx",g->lpVtbl->OpenStream(g,"A",0,X,0,&m2)); if(m2)m2->lpVtbl->Release(m2); m2=0;
 lg("again read %lx",g->lpVtbl->OpenStream(g,"A",0,STGM_READ|STGM_SHARE_EXCLUSIVE,0,&m2)); if(m2)m2->lpVtbl->Release(m2);
 lg("rename open %lx",g->lpVtbl->RenameElement(g,"A","B")); lg("write %lx",m->lpVtbl->Write(m,"hello",5,&n));
 lg("storage %lx",g->lpVtbl->CreateStorage(g,"S",X,0,0,&s)); lg("again %lx",g->lpVtbl->OpenStorage(g,"S",0,X,0,0,&s2)); if(s2)s2->lpVtbl->Release(s2);
 lg("create over open %lx",g->lpVtbl->CreateStream(g,"S",X,0,0,&m2)); m2=0; lg("open stream as storage %lx",g->lpVtbl->OpenStorage(g,"A",0,X,0,0,&s2)); lg("open storage as stream %lx",g->lpVtbl->OpenStream(g,"S",0,X,0,&m2));
 lg("none %lx",g->lpVtbl->OpenStream(g,"N",0,X,0,&m2)); lg("destroy none %lx",g->lpVtbl->DestroyElement(g,"N")); lg("destroy open %lx",g->lpVtbl->DestroyElement(g,"A")); lg("write then %lx",m->lpVtbl->Write(m,"x",1,&n)); lg("seek then %lx",m->lpVtbl->Seek(m,z,0,0)); lg("left %lu",m->lpVtbl->Release(m));
 lg("read only %lx",g->lpVtbl->CreateStream(g,"R",STGM_READ|STGM_SHARE_EXCLUSIVE,0,0,&m)); if(m){ lg("write %lx",m->lpVtbl->Write(m,"x",1,&n)); lg("setsize %lx",m->lpVtbl->SetSize(m,u)); lg("read %lx",m->lpVtbl->Read(m,b,1,&n)); m->lpVtbl->Release(m);} m=0;
 lg("write only %lx",g->lpVtbl->CreateStream(g,"W",STGM_WRITE|STGM_SHARE_EXCLUSIVE,0,0,&m)); if(m){ lg("read %lx",m->lpVtbl->Read(m,b,1,&n)); lg("stat %lx",m->lpVtbl->Stat(m,&st,1)); lg("mode %lx",st.grfMode); lg("type %lx",st.type); lg("locks %lx",st.grfLocksSupported); m->lpVtbl->Release(m);} 
 lg("stat root %lx",g->lpVtbl->Stat(g,&st,0)); lg("name %lx",(DWORD)st.pwcsName); lg("mode %lx",st.grfMode); lg("stat sub %lx",s->lpVtbl->Stat(s,&st,0)); lg("mode %lx",st.grfMode); lg("size %lx",st.cbSize.LowPart);
 lg("move open %lx",g->lpVtbl->MoveElementTo(g,"S",g,"T",0)); lg("move to itself %lx",g->lpVtbl->MoveElementTo(g,"W",g,"W",0)); lg("bad move %lx",g->lpVtbl->MoveElementTo(g,"W",g,"Y",2));
 lg("commit sub %lx",s->lpVtbl->Commit(s,0)); lg("release root %lu",g->lpVtbl->Release(g)); lg("sub after %lx",s->lpVtbl->Commit(s,0)); lg("addref %lu",s->lpVtbl->AddRef(s)); lg("rel %lu",s->lpVtbl->Release(s)); lg("rel %lu",s->lpVtbl->Release(s)); 
 lg("open reading %lx",StgOpenStorageOnILockBytes(lb,0,STGM_READ|STGM_SHARE_EXCLUSIVE|tx,0,0,&g)); if(g){ lg("create %lx",g->lpVtbl->CreateStream(g,"Q",X,0,0,&m)); lg("open rw %lx",g->lpVtbl->OpenStorage(g,"S",0,X,0,0,&s)); lg("open r %lx",g->lpVtbl->OpenStorage(g,"S",0,STGM_READ|STGM_SHARE_EXCLUSIVE,0,0,&t)); lg("commit %lx",g->lpVtbl->Commit(g,0)); lg("class %lx",g->lpVtbl->SetClass(g,&IID_IUnknown)); g->lpVtbl->Release(g);} lb->lpVtbl->Release(lb); }
int PASCAL WinMain(HINSTANCE a, HINSTANCE c, LPSTR d, int i){ lf=_lcreat("C:\\TWICE.LOG",0); OleInitialize(0); go(0); go(STGM_TRANSACTED); lg("DONE",0); _lclose(lf); OleUninitialize(); return 0; }
