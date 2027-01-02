/* opens each C:\R*.STG, walks it, and logs every element with its size and a sum */
#include <windows.h>
#include <compobj.h>
#include <storage.h>
static HFILE lf; static BYTE b[8192];
static void lg(LPSTR s){ _lwrite(lf,s,lstrlen(s)); }
static void walk(LPSTORAGE g,int depth){ LPENUMSTATSTG e=0; STATSTG st; ULONG n; char s[120]; LPMALLOC mal; CoGetMalloc(1,&mal);
 if(g->lpVtbl->EnumElements(g,0,0,0,&e)) { lg("no enum\r\n"); return; }
 while(e->lpVtbl->Next(e,1,&st,&n)==0){ DWORD sum=0,tot=0; 
  if(st.type==STGTY_STREAM){ LPSTREAM m; if(!g->lpVtbl->OpenStream(g,st.pwcsName,0,STGM_READ|STGM_SHARE_EXCLUSIVE,0,&m)){ for(;;){ UINT k; if(m->lpVtbl->Read(m,b,sizeof b,&n)||!n)break; for(k=0;k<(UINT)n;k++)sum=sum*31+b[k]; tot+=n;} m->lpVtbl->Release(m);} }
  wsprintf(s,"%d %s %lu %lu %lu %08lx %08lx\r\n",depth,st.pwcsName,st.type,st.cbSize.LowPart,tot,st.grfStateBits,sum); lg(s);
  if(st.type==STGTY_STORAGE){ LPSTORAGE k; if(!g->lpVtbl->OpenStorage(g,st.pwcsName,0,STGM_READ|STGM_SHARE_EXCLUSIVE,0,0,&k)){ walk(k,depth+1); k->lpVtbl->Release(k);} else lg("cannot open\r\n"); }
  mal->lpVtbl->Free(mal,st.pwcsName); }
 e->lpVtbl->Release(e); mal->lpVtbl->Release(mal); }
int PASCAL WinMain(HINSTANCE a, HINSTANCE c, LPSTR d, int i){ char p[40],s[60]; LPSTORAGE g; HRESULT h;
 lf=_lcreat("C:\\RDALL.LOG",0); CoInitialize(0);
 for(i=1;i<=12;i++){ wsprintf(p,"C:\\R%d.STG",i); h=StgOpenStorage(p,0,STGM_READ|STGM_SHARE_DENY_WRITE,0,0,&g); wsprintf(s,"== %d %08lx\r\n",i,(DWORD)h); lg(s); if(!h){ walk(g,0); g->lpVtbl->Release(g);} }
 lg("DONE\r\n"); _lclose(lf); return 0; }
