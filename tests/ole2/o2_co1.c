/* o2_co1.c - \1CompObj from other versions of Windows, with and without a
 * ProgID; UpdateClsid; streams on memory that is there already. */
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <shellapi.h>
#include <string.h>
static HFILE lf; static void lg(LPSTR f, DWORD a, DWORD b){ char s[120]; wsprintf(s,f,a,b); lstrcat(s,"\r\n"); _lwrite(lf,s,lstrlen(s)); }
#define X (STGM_READWRITE|STGM_SHARE_EXCLUSIVE)
static const CLSID A={0xAABBCC01L,1,1,{1,2,3,4,5,6,7,8}}, B={0xAABBCC02L,1,1,{1,2,3,4,5,6,7,8}}, C={0xAABBCC03L,1,1,{1,2,3,4,5,6,7,8}};
typedef void (FAR PASCAL *UC)(CLSID FAR *);
typedef HRESULT (FAR PASCAL *RS)(LPSTREAM, LPSTR FAR *);
int PASCAL WinMain(HINSTANCE a, HINSTANCE c, LPSTR d, int i){ LPLOCKBYTES lb; LPSTORAGE g; LPSTREAM m; ULONG n; LARGE_INTEGER z={0,0}; CLIPFORMAT cf; LPSTR t; HRESULT h; static DWORD vers[]={0x0A03,0x0B03,0x0005,0x0004,0x00000A04,0x00020006L,0,0xFFFFFFFFL}; static BYTE b[200]; CLSID x; UC uc; STATSTG st; LPMALLOC mal; static char key[120]; HINSTANCE o=GetModuleHandle("OLE2");
 lf=_lcreat("C:\\CO1.LOG",0); OleInitialize(0); CoGetMalloc(1,&mal);
 CreateILockBytesOnHGlobal(0,TRUE,&lb); StgCreateDocfileOnILockBytes(lb,STGM_CREATE|X,0,&g); WriteClassStg(g,&A); cf=RegisterClipboardFormat("My Format"); lg("write %lx",WriteFmtUserTypeStg(g,cf,"Type"),0);
 g->lpVtbl->OpenStream(g,"\1CompObj",0,X,0,&m); m->lpVtbl->Read(m,b,sizeof b,&n); lg("size %lu",n,0); { static char h2[500]; int k; for(k=0;k<(int)n;k++) wsprintf(h2+k*3,"%02x ",b[k]); lstrcat(h2,"\r\n"); _lwrite(lf,h2,lstrlen(h2)); }
 for(i=0;i<8;i++){ z.LowPart=4; m->lpVtbl->Seek(m,z,0,0); m->lpVtbl->Write(m,&vers[i],4,&n); m->lpVtbl->Release(m); cf=0; t=0; h=ReadFmtUserTypeStg(g,&cf,&t); lg("version %08lx: read %lx",vers[i],h); if(t){ _lwrite(lf,t,lstrlen(t)); lg(" format same %ld",cf==RegisterClipboardFormat("My Format"),0); mal->lpVtbl->Free(mal,t);} g->lpVtbl->OpenStream(g,"\1CompObj",0,X,0,&m); }
 z.LowPart=0; m->lpVtbl->Seek(m,z,0,0); vers[0]=0; m->lpVtbl->Write(m,&vers[0],4,&n); z.LowPart=8; m->lpVtbl->Seek(m,z,0,0); m->lpVtbl->Write(m,&vers[0],4,&n); m->lpVtbl->Release(m); t=0; lg("first and third dword 0: read %lx",ReadFmtUserTypeStg(g,&cf,&t),0);
 lg("none: read %lx",(g->lpVtbl->DestroyElement(g,"\1CompObj"),ReadFmtUserTypeStg(g,&cf,&t)),0); cf=7; t=(LPSTR)key; lg("null outputs %lx",ReadFmtUserTypeStg(g,0,0),0); lg("no type %lx",WriteFmtUserTypeStg(g,0,0),0); t=(LPSTR)key; h=ReadFmtUserTypeStg(g,&cf,&t); lg("read %lx type %lx",h,(DWORD)t); lg("format %lx",cf,0);
 lg("doc bit without stream %lx",((HRESULT (FAR PASCAL *)(LPSTORAGE))GetProcAddress(o,MAKEINTRESOURCE(64)))(g),0); lg("convert %lx",GetConvertStg(g),0); lg("set convert %lx",SetConvertStg(g,TRUE),0); lg("convert %lx",GetConvertStg(g),0);
 RegSetValue(HKEY_CLASSES_ROOT,"Own.One",REG_SZ,"One",3); RegSetValue(HKEY_CLASSES_ROOT,"Own.One\\CLSID",REG_SZ,"{AABBCC01-0001-0001-0102-030405060708}",38); RegSetValue(HKEY_CLASSES_ROOT,"CLSID\\{AABBCC01-0001-0001-0102-030405060708}",REG_SZ,"One",3); RegSetValue(HKEY_CLASSES_ROOT,"CLSID\\{AABBCC01-0001-0001-0102-030405060708}\\ProgID",REG_SZ,"Own.One",7); RegSetValue(HKEY_CLASSES_ROOT,"CLSID\\{AABBCC02-0001-0001-0102-030405060708}",REG_SZ,"Two",3); RegSetValue(HKEY_CLASSES_ROOT,"CLSID\\{AABBCC03-0001-0001-0102-030405060708}",REG_SZ,"Three",5);
 uc=(UC)GetProcAddress(o,MAKEINTRESOURCE(98)); x=A; uc(&x); lg("update none: same %ld",!_fmemcmp(&x,&A,16),0); lg("treat as %lx",CoTreatAsClass(&A,&B),0); x=A; uc(&x); lg("update: B %ld",!_fmemcmp(&x,&B,16),0); lg("auto %lx",OleSetAutoConvert(&A,&C),0); x=A; uc(&x); lg("update: C %ld",!_fmemcmp(&x,&C,16),0);
 lg("write with progid %lx",WriteFmtUserTypeStg(g,CF_BITMAP,"T"),0); g->lpVtbl->OpenStream(g,"\1CompObj",0,X,0,&m); m->lpVtbl->Read(m,b,sizeof b,&n); lg("size %lu",n,0); { static char h2[500]; int k; for(k=0;k<(int)n;k++) wsprintf(h2+k*3,"%02x ",b[k]); lstrcat(h2,"\r\n"); _lwrite(lf,h2,lstrlen(h2)); } m->lpVtbl->Release(m);
 CreateStreamOnHGlobal(0,TRUE,&m); lg("size new %lx",(m->lpVtbl->Stat(m,&st,1),st.cbSize.LowPart),0); z.LowPart=5; m->lpVtbl->Seek(m,z,0,0); m->lpVtbl->Write(m,"xy",2,&n); z.LowPart=0; m->lpVtbl->Seek(m,z,0,0); n=99; lg("stat name %lx ptr %lx",m->lpVtbl->Stat(m,&st,0),(DWORD)st.pwcsName); lg("mode %lx type %lx",st.grfMode,st.type);
 { HGLOBAL hg=GlobalAlloc(GMEM_MOVEABLE|GMEM_SHARE,100); HGLOBAL h3; LPSTREAM m2; lg("on 100: %lx",CreateStreamOnHGlobal(hg,FALSE,&m2),0); m2->lpVtbl->Stat(m2,&st,1); lg("size %ld, GlobalSize %ld",st.cbSize.LowPart,GlobalSize(hg)); GetHGlobalFromStream(m2,&h3); lg("same %ld",h3==hg,0); m2->lpVtbl->Release(m2); lg("kept %ld",GlobalSize(hg)!=0,0); lg("bad handle %lx",CreateStreamOnHGlobal((HGLOBAL)0x1234,FALSE,&m2),0); lg("storage's stream: %lx",(g->lpVtbl->CreateStream(g,"Q",X,0,0,&m2),GetHGlobalFromStream(m2,&h3)),0); m2->lpVtbl->Release(m2); }
 lg("DONE",0,0); _lclose(lf); OleUninitialize(); return 0; }
