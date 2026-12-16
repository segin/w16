# ifaces.spec - the OLE 2 interfaces w16's OLE32 carries between Win32 and
# 16-bit OLE 2 (tools/mkole32.py: the kinds). The methods in vtable order,
# from the OLE 2 SDK's declarations; the IIDs are the SDK's.

iface IUnknown 00000000-0000-0000-C000-000000000046

iface IClassFactory IUnknown 00000001-0000-0000-C000-000000000046
CreateInstance H I:IUnknown G Q:1
LockServer H w

iface ILockBytes IUnknown 0000000A-0000-0000-C000-000000000046
ReadAt H q bi:2 l p4
WriteAt H q bi:2 l p4
Flush H
SetSize H q
LockRegion H q q l
UnlockRegion H q q l
Stat H stat l

iface IStream IUnknown 0000000C-0000-0000-C000-000000000046
Read H bi:1 l p4
Write H bi:1 l p4
Seek H q l pq
SetSize H q
CopyTo H I:IStream q pq pq
Commit H l
Revert H
LockRegion H q q l
UnlockRegion H q q l
Stat H stat l
Clone H O:IStream

iface IEnumSTATSTG IUnknown 0000000D-0000-0000-C000-000000000046
Next H l astat:0:2 p4
Skip H l
Reset H
Clone H O:IEnumSTATSTG

iface IStorage IUnknown 0000000B-0000-0000-C000-000000000046
CreateStream H s l l l O:IStream
OpenStream H s l l l O:IStream
CreateStorage H s l l l O:IStorage
OpenStorage H s I:IStorage l snb l O:IStorage
CopyTo H l giid:0 snb I:IStorage
MoveElementTo H s I:IStorage s l
Commit H l
Revert H
EnumElements H l l l O:IEnumSTATSTG
DestroyElement H s
RenameElement H s s
SetElementTimes H s b8 b8 b8
SetClass H G
SetStateBits H l l
Stat H stat l

iface IRootStorage IUnknown 00000012-0000-0000-C000-000000000046
SwitchToFile H s

iface IPersist IUnknown 0000010C-0000-0000-C000-000000000046
GetClassID H G

iface IPersistStream IPersist 00000109-0000-0000-C000-000000000046
IsDirty H
Load H I:IStream
Save H I:IStream w
GetSizeMax H pq

iface IPersistStorage IPersist 0000010A-0000-0000-C000-000000000046
IsDirty H
InitNew H I:IStorage
Load H I:IStorage
Save H I:IStorage w
SaveCompleted H I:IStorage
HandsOffStorage H

iface IPersistFile IPersist 0000010B-0000-0000-C000-000000000046
IsDirty H
Load H s l
Save H s w
SaveCompleted H s
GetCurFile H so

iface IEnumUnknown IUnknown 00000100-0000-0000-C000-000000000046
Next H l aunk:IUnknown:0:2 p4
Skip H l
Reset H
Clone H O:IEnumUnknown

iface IEnumString IUnknown 00000101-0000-0000-C000-000000000046
Next H l astr:0:2 p4
Skip H l
Reset H
Clone H O:IEnumString

iface IEnumMoniker IUnknown 00000102-0000-0000-C000-000000000046
Next H l aunk:IMoniker:0:2 p4
Skip H l
Reset H
Clone H O:IEnumMoniker

iface IEnumFORMATETC IUnknown 00000103-0000-0000-C000-000000000046
Next H l afmt:0:2 p4
Skip H l
Reset H
Clone H O:IEnumFORMATETC

iface IEnumOLEVERB IUnknown 00000104-0000-0000-C000-000000000046
Next H l averb:0:2 p4
Skip H l
Reset H
Clone H O:IEnumOLEVERB

iface IEnumSTATDATA IUnknown 00000105-0000-0000-C000-000000000046
Next H l adata:0:2 p4
Skip H l
Reset H
Clone H O:IEnumSTATDATA

iface IMoniker IPersistStream 0000000F-0000-0000-C000-000000000046
BindToObject H I:IBindCtx I:IMoniker G Q:2
BindToStorage H I:IBindCtx I:IMoniker G Q:2
Reduce X I:IBindCtx l l l
ComposeWith H I:IMoniker w O:IMoniker
Enum H w O:IEnumMoniker
IsEqual H I:IMoniker
Hash H p4
IsRunning H I:IBindCtx I:IMoniker I:IMoniker
GetTimeOfLastChange H I:IBindCtx I:IMoniker b8
Inverse H O:IMoniker
CommonPrefixWith H I:IMoniker O:IMoniker
RelativePathTo H I:IMoniker O:IMoniker
GetDisplayName H I:IBindCtx I:IMoniker so
ParseDisplayName H I:IBindCtx I:IMoniker s p4 O:IMoniker
IsSystemMoniker H p4

iface IBindCtx IUnknown 0000000E-0000-0000-C000-000000000046
RegisterObjectBound H I:IUnknown
RevokeObjectBound H I:IUnknown
ReleaseBoundObjects H
SetBindOptions H b16
GetBindOptions H b16
GetRunningObjectTable H O:IRunningObjectTable
RegisterObjectParam H s I:IUnknown
GetObjectParam H s O:IUnknown
EnumObjectParam H O:IEnumString
RevokeObjectParam H s

iface IRunningObjectTable IUnknown 00000010-0000-0000-C000-000000000046
Register H l I:IUnknown I:IMoniker p4
Revoke H l
IsRunning H I:IMoniker
GetObject H I:IMoniker O:IUnknown
NoteChangeTime H l b8
GetTimeOfLastChange H I:IMoniker b8
EnumRunning H O:IEnumMoniker

iface IAdviseSink IUnknown 0000010F-0000-0000-C000-000000000046
OnDataChange V fmt medr
OnViewChange V l l
OnRename V I:IMoniker
OnSave V
OnClose V

iface IAdviseSink2 IAdviseSink 00000125-0000-0000-C000-000000000046
OnLinkSrcChange V I:IMoniker

iface IDataObject IUnknown 0000010E-0000-0000-C000-000000000046
GetData H fmt med
GetDataHere H fmt medh
QueryGetData H fmt
GetCanonicalFormatEtc H fmt fmto
SetData H fmt medi:2 w
EnumFormatEtc H l O:IEnumFORMATETC
DAdvise H fmt l I:IAdviseSink p4
DUnadvise H l
EnumDAdvise H O:IEnumSTATDATA

iface IOleAdviseHolder IUnknown 00000111-0000-0000-C000-000000000046
Advise H I:IAdviseSink p4
Unadvise H l
EnumAdvise H O:IEnumSTATDATA
SendOnRename H I:IMoniker
SendOnSave H
SendOnClose H

iface IDataAdviseHolder IUnknown 00000110-0000-0000-C000-000000000046
Advise H I:IDataObject fmt l I:IAdviseSink p4
Unadvise H l
EnumAdvise H O:IEnumSTATDATA
SendOnDataChange H I:IDataObject l l

iface IParseDisplayName IUnknown 0000011A-0000-0000-C000-000000000046
ParseDisplayName H I:IBindCtx s p4 O:IMoniker

iface IOleContainer IParseDisplayName 0000011B-0000-0000-C000-000000000046
EnumObjects H l O:IEnumUnknown
LockContainer H w

iface IOleItemContainer IOleContainer 0000011C-0000-0000-C000-000000000046
GetObject H s l I:IBindCtx G Q:3
GetObjectStorage H s I:IBindCtx G Q:2
IsRunning H s

iface IOleClientSite IUnknown 00000118-0000-0000-C000-000000000046
SaveObject H
GetMoniker H l l O:IMoniker
GetContainer H O:IOleContainer
ShowObject H
OnShowWindow H w
RequestNewObjectLayout H

iface IOleObject IUnknown 00000112-0000-0000-C000-000000000046
SetClientSite H I:IOleClientSite
GetClientSite H O:IOleClientSite
SetHostNames H s s
Close H l
SetMoniker H l I:IMoniker
GetMoniker H l l O:IMoniker
InitFromData H I:IDataObject w l
GetClipboardData H l O:IDataObject
DoVerb H l m I:IOleClientSite l h r
EnumVerbs H O:IEnumOLEVERB
Update H
IsUpToDate H
GetUserClassID H G
GetUserType H l so
SetExtent H l b8
GetExtent H l b8
Advise H I:IAdviseSink p4
Unadvise H l
EnumAdvise H O:IEnumSTATDATA
GetMiscStatus H l p4
SetColorScheme H pal

iface IOleLink IUnknown 0000011D-0000-0000-C000-000000000046
SetUpdateOptions H l
GetUpdateOptions H p4
SetSourceMoniker H I:IMoniker G
GetSourceMoniker H O:IMoniker
SetSourceDisplayName H s
GetSourceDisplayName H so
BindToSource H l I:IBindCtx
BindIfRunning H
GetBoundSource H O:IUnknown
UnbindSource H
Update H I:IBindCtx

iface IOleWindow IUnknown 00000114-0000-0000-C000-000000000046
GetWindow H p2
ContextSensitiveHelp H w

iface IOleInPlaceObject IOleWindow 00000113-0000-0000-C000-000000000046
InPlaceDeactivate H
UIDeactivate H
SetObjectRects H r r
ReactivateAndUndo H

iface IOleInPlaceUIWindow IOleWindow 00000115-0000-0000-C000-000000000046
GetBorder H ro
RequestBorderSpace H r
SetBorderSpace H r
SetActiveObject H I:IOleInPlaceActiveObject s

iface IOleInPlaceActiveObject IOleWindow 00000117-0000-0000-C000-000000000046
TranslateAccelerator H m
OnFrameWindowActivate H w
OnDocWindowActivate H w
ResizeBorder H r I:IOleInPlaceUIWindow w
EnableModeless H w

iface IOleInPlaceFrame IOleInPlaceUIWindow 00000116-0000-0000-C000-000000000046
InsertMenus H h b24
SetMenu H h h h
RemoveMenus H h
SetStatusText H s
EnableModeless H w
TranslateAccelerator H m w

iface IOleInPlaceSite IOleWindow 00000119-0000-0000-C000-000000000046
CanInPlaceActivate H
OnInPlaceActivate H
OnUIActivate H
GetWindowContext H O:IOleInPlaceFrame O:IOleInPlaceUIWindow ro ro oifi
Scroll H sz
OnUIDeactivate H w
OnInPlaceDeactivate H
DiscardUndoState H
DeactivateAndUndo H
OnPosRectChange H r

iface IViewObject IUnknown 0000010D-0000-0000-C000-000000000046
Draw H+ l l l td h h b16 b16 fn l
GetColorSet X l l l td h l
Freeze H l l l p4
Unfreeze H l
SetAdvise H l l I:IAdviseSink
GetAdvise H p4 p4 O:IAdviseSink

iface IViewObject2 IViewObject 00000127-0000-0000-C000-000000000046
GetExtent H l l td b8

iface IOleCache IUnknown 0000011E-0000-0000-C000-000000000046
Cache H fmt l p4
Uncache H l
EnumCache H O:IEnumSTATDATA
InitCache H I:IDataObject
SetData H fmt medi:2 w

iface IOleCache2 IOleCache 00000128-0000-0000-C000-000000000046
UpdateCache H I:IDataObject l l
DiscardCache H l

iface IOleCacheControl IUnknown 00000129-0000-0000-C000-000000000046
OnRun H I:IDataObject
OnStop H

iface IRunnableObject IUnknown 00000126-0000-0000-C000-000000000046
GetRunningClass H G
Run H I:IBindCtx
IsRunning W
LockRunning H w w
SetContainedObject H w

iface IDropSource IUnknown 00000121-0000-0000-C000-000000000046
QueryContinueDrag H w l
GiveFeedback H l

iface IDropTarget IUnknown 00000122-0000-0000-C000-000000000046
DragEnter H I:IDataObject l q p4
DragOver H l q p4
DragLeave H
Drop H I:IDataObject l q p4

iface IExternalConnection IUnknown 00000019-0000-0000-C000-000000000046
AddConnection D l l
ReleaseConnection D l l w

iface IMessageFilter IUnknown 00000016-0000-0000-C000-000000000046
HandleInComingCall D l h l l
RetryRejectedCall D h l l
MessagePending D h l l
