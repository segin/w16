# funcs.spec - w16's OLE32 functions that call 16-bit OLE 2's own
# (tools/mkole32.py). NAME RET MODULE.NAME16 ARG... (an unknown module
# finds the name in COMPOBJ, OLE2 or STORAGE: ole16, proxy.c). Names
# ending in 16 are helpers of hand-written functions (ole32.c).

# COMPOBJ
CoInitialize H COMPOBJ.COINITIALIZE z
CoUninitialize V COMPOBJ.COUNINITIALIZE
CoGetCurrentProcess D COMPOBJ.COGETCURRENTPROCESS
CoCreateGuid H COMPOBJ.COCREATEGUID G
CLSIDFromProgID H COMPOBJ.CLSIDFROMPROGID s G
ProgIDFromCLSID H COMPOBJ.PROGIDFROMCLSID G so
CoGetClassObject16 H COMPOBJ.COGETCLASSOBJECT G l z G Q:3
CoRegisterClassObject H COMPOBJ.COREGISTERCLASSOBJECT G I:IUnknown l l p4
CoRevokeClassObject H COMPOBJ.COREVOKECLASSOBJECT l
CoDisconnectObject H COMPOBJ.CODISCONNECTOBJECT I:IUnknown l
CoLockObjectExternal H COMPOBJ.COLOCKOBJECTEXTERNAL I:IUnknown w w
CoIsHandlerConnected W COMPOBJ.COISHANDLERCONNECTED I:IUnknown
CoIsOle1Class W COMPOBJ.COISOLE1CLASS G
CoGetTreatAsClass H COMPOBJ.COGETTREATASCLASS G G
CoTreatAsClass H COMPOBJ.COTREATASCLASS G G
CoRegisterMessageFilter H COMPOBJ.COREGISTERMESSAGEFILTER I:IMessageFilter O:IMessageFilter
CoMarshalInterface H COMPOBJ.COMARSHALINTERFACE I:IStream G I:IUnknown l z l
CoUnmarshalInterface H COMPOBJ.COUNMARSHALINTERFACE I:IStream G Q:1
CoReleaseMarshalData H COMPOBJ.CORELEASEMARSHALDATA I:IStream
CoGetMarshalSizeMax H COMPOBJ.COGETMARSHALSIZEMAX p4 G I:IUnknown l z l
CoMarshalHresult H COMPOBJ.COMARSHALHRESULT I:IStream l
CoUnmarshalHresult H COMPOBJ.COUNMARSHALHRESULT I:IStream p4
CoFreeAllLibraries16 V COMPOBJ.COFREEALLLIBRARIES
CoFreeUnusedLibraries16 V COMPOBJ.COFREEUNUSEDLIBRARIES

# monikers, the running object table (OLE2)
GetRunningObjectTable H OLE2.GETRUNNINGOBJECTTABLE l O:IRunningObjectTable
CreateBindCtx H OLE2.CREATEBINDCTX l O:IBindCtx
CreateFileMoniker H OLE2.CREATEFILEMONIKER s O:IMoniker
CreateItemMoniker H OLE2.CREATEITEMMONIKER s s O:IMoniker
CreateAntiMoniker H OLE2.CREATEANTIMONIKER O:IMoniker
CreatePointerMoniker H OLE2.CREATEPOINTERMONIKER I:IUnknown O:IMoniker
CreateGenericComposite H OLE2.CREATEGENERICCOMPOSITE I:IMoniker I:IMoniker O:IMoniker
BindMoniker H OLE2.BINDMONIKER I:IMoniker l G Q:2
MkParseDisplayName H OLE2.MKPARSEDISPLAYNAME I:IBindCtx s p4 O:IMoniker
MonikerRelativePathTo H OLE2.MONIKERRELATIVEPATHTO I:IMoniker I:IMoniker O:IMoniker w
MonikerCommonPrefixWith H OLE2.MONIKERCOMMONPREFIXWITH I:IMoniker I:IMoniker O:IMoniker
GetClassFile16 H OLE2.GETCLASSFILE s G

# structured storage (STORAGE)
StgCreateDocfile H STORAGE.STGCREATEDOCFILE s l l O:IStorage
StgCreateDocfileOnILockBytes H STORAGE.STGCREATEDOCFILEONILOCKBYTES I:ILockBytes l l O:IStorage
StgOpenStorage H STORAGE.STGOPENSTORAGE s I:IStorage l snb l O:IStorage
StgOpenStorageOnILockBytes H STORAGE.STGOPENSTORAGEONILOCKBYTES I:ILockBytes I:IStorage l snb l O:IStorage
StgIsStorageFile H STORAGE.STGISSTORAGEFILE s
StgIsStorageILockBytes H STORAGE.STGISSTORAGEILOCKBYTES I:ILockBytes
StgSetTimes H STORAGE.STGSETTIMES s b8 b8 b8
ReadClassStg H OLE2.READCLASSSTG I:IStorage G
WriteClassStg H OLE2.WRITECLASSSTG I:IStorage G
ReadClassStm H OLE2.READCLASSSTM I:IStream G
WriteClassStm H OLE2.WRITECLASSSTM I:IStream G
ReadFmtUserTypeStg H OLE2.READFMTUSERTYPESTG I:IStorage p2 so
WriteFmtUserTypeStg H OLE2.WRITEFMTUSERTYPESTG I:IStorage w s
GetConvertStg H OLE2.GETCONVERTSTG I:IStorage
SetConvertStg H OLE2.SETCONVERTSTG I:IStorage w

# OLE2: objects
OleInitialize H OLE2.OLEINITIALIZE z
OleUninitialize V OLE2.OLEUNINITIALIZE
OleCreate H OLE2.OLECREATE G G l fmt I:IOleClientSite I:IStorage Q:1
OleCreateFromData H OLE2.OLECREATEFROMDATA I:IDataObject G l fmt I:IOleClientSite I:IStorage Q:1
OleCreateFromFile H OLE2.OLECREATEFROMFILE G s G l fmt I:IOleClientSite I:IStorage Q:2
OleCreateLink H OLE2.OLECREATELINK I:IMoniker G l fmt I:IOleClientSite I:IStorage Q:1
OleCreateLinkFromData H OLE2.OLECREATELINKFROMDATA I:IDataObject G l fmt I:IOleClientSite I:IStorage Q:1
OleCreateLinkToFile H OLE2.OLECREATELINKTOFILE s G l fmt I:IOleClientSite I:IStorage Q:1
OleCreateStaticFromData H OLE2.OLECREATESTATICFROMDATA I:IDataObject G l fmt I:IOleClientSite I:IStorage Q:1
OleCreateDefaultHandler H OLE2.OLECREATEDEFAULTHANDLER G I:IUnknown G Q:2
OleCreateEmbeddingHelper H OLE2.OLECREATEEMBEDDINGHELPER G I:IUnknown l I:IClassFactory G Q:4
CreateDataCache H OLE2.CREATEDATACACHE I:IUnknown G G Q:2
CreateDataAdviseHolder H OLE2.CREATEDATAADVISEHOLDER O:IDataAdviseHolder
CreateOleAdviseHolder H OLE2.CREATEOLEADVISEHOLDER O:IOleAdviseHolder
OleLoad H OLE2.OLELOAD I:IStorage G I:IOleClientSite Q:1
OleSave H OLE2.OLESAVE I:IPersistStorage I:IStorage w
OleLoadFromStream H OLE2.OLELOADFROMSTREAM I:IStream G Q:1
OleSaveToStream16 H OLE2.OLESAVETOSTREAM I:IPersistStream I:IStream
OleQueryCreateFromData H OLE2.OLEQUERYCREATEFROMDATA I:IDataObject
OleQueryLinkFromData H OLE2.OLEQUERYLINKFROMDATA I:IDataObject
OleRun H OLE2.OLERUN I:IUnknown
OleIsRunning W OLE2.OLEISRUNNING I:IOleObject
OleLockRunning H OLE2.OLELOCKRUNNING I:IUnknown w w
OleSetContainedObject H OLE2.OLESETCONTAINEDOBJECT I:IUnknown w
OleNoteObjectVisible H OLE2.OLENOTEOBJECTVISIBLE I:IUnknown w
OleDraw H OLE2.OLEDRAW I:IUnknown l h r
OleRegGetUserType H OLE2.OLEREGGETUSERTYPE G l so
OleRegGetMiscStatus H OLE2.OLEREGGETMISCSTATUS G l p4
OleRegEnumFormatEtc H OLE2.OLEREGENUMFORMATETC G l O:IEnumFORMATETC
OleRegEnumVerbs H OLE2.OLEREGENUMVERBS G O:IEnumOLEVERB
OleGetAutoConvert H OLE2.OLEGETAUTOCONVERT G G
OleSetAutoConvert H OLE2.OLESETAUTOCONVERT G G
OleDoAutoConvert H OLE2.OLEDOAUTOCONVERT I:IStorage G
OleGetIconOfClass16 Y OLE2.OLEGETICONOFCLASS G s w
OleGetIconOfFile16 Y OLE2.OLEGETICONOFFILE s w
OleMetafilePictFromIconAndLabel16 Y OLE2.OLEMETAFILEPICTFROMICONANDLABEL h s s w

# OLE2: the clipboard, drag and drop, in-place menus
OleGetClipboard H OLE2.OLEGETCLIPBOARD O:IDataObject
OleSetClipboard H OLE2.OLESETCLIPBOARD I:IDataObject
OleFlushClipboard H OLE2.OLEFLUSHCLIPBOARD
OleIsCurrentClipboard H OLE2.OLEISCURRENTCLIPBOARD I:IDataObject
DoDragDrop H OLE2.DODRAGDROP I:IDataObject I:IDropSource l p4
RegisterDragDrop H OLE2.REGISTERDRAGDROP h I:IDropTarget
RevokeDragDrop16 H OLE2.REVOKEDRAGDROP h
OleCreateMenuDescriptor Y OLE2.OLECREATEMENUDESCRIPTOR h b24
OleDestroyMenuDescriptor H OLE2.OLEDESTROYMENUDESCRIPTOR h
OleSetMenuDescriptor H OLE2.OLESETMENUDESCRIPTOR h h h I:IOleInPlaceFrame I:IOleInPlaceActiveObject
OleTranslateAccelerator H OLE2.OLETRANSLATEACCELERATOR I:IOleInPlaceFrame oifi m
IsAccelerator W OLE2.ISACCELERATOR h i m p2
