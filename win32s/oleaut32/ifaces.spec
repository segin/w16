# ifaces.spec - the Automation interfaces w16's OLEAUT32 carries between
# Win32 and 16-bit OLE 2 (OLE2DISP, TYPELIB) through OLE32's engine
# (tools/mkole32.py: the kinds). Methods in vtable order, from the OLE 2
# SDK's declarations; the IIDs are the SDK's.

extern IUnknown 3

iface IDispatch IUnknown 00020400-0000-0000-C000-000000000046
GetTypeInfoCount H p2
GetTypeInfo H w l O:ITypeInfo
GetIDsOfNames H G names:2 w l b4n:2
Invoke H l G l w disp varo exc p2

iface IEnumVARIANT IUnknown 00020404-0000-0000-C000-000000000046
Next H l avar:0:2 p4
Skip H l
Reset H
Clone H O:IEnumVARIANT

iface ITypeComp IUnknown 00020403-0000-0000-C000-000000000046
Bind H s l w O:ITypeInfo p2 bindp:4:3
BindType H s l O:ITypeInfo O:ITypeComp

iface ITypeInfo IUnknown 00020401-0000-0000-C000-000000000046
GetTypeAttr H tao
GetTypeComp H O:ITypeComp
GetFuncDesc H w fdo
GetVarDesc H w vdo
GetNames H l abstro:2:3 w p2
GetRefTypeOfImplType H w p4
GetImplTypeFlags H w p2
GetIDsOfNames H names:1 w b4n:1
Invoke L l l w disp varo exc p2
GetDocumentation H l bstro bstro p4 bstro
GetDllEntry H l w bstro bstro p2
GetRefTypeInfo H l O:ITypeInfo
AddressOfMember X l w l
CreateInstance H I:IUnknown G Q:1
GetMops H l bstro
GetContainingTypeLib H O:ITypeLib p2
ReleaseTypeAttr V tar
ReleaseFuncDesc V fdr
ReleaseVarDesc V vdr

iface ITypeLib IUnknown 00020402-0000-0000-C000-000000000046
GetTypeInfoCount W
GetTypeInfo H w O:ITypeInfo
GetTypeInfoType H w p2
GetTypeInfoOfGuid H G O:ITypeInfo
GetLibAttr H tlo
GetTypeComp H O:ITypeComp
GetDocumentation H i bstro bstro p4 bstro
IsName H sio l p2
FindName H sio l aunkc:ITypeInfo:4 bcnt:4 b2
ReleaseTLibAttr V tlr

# (creating type libraries: not carried yet; their methods E_NOTIMPL)
iface ICreateTypeInfo IUnknown 00020405-0000-0000-C000-000000000046
SetGuid H G
SetTypeFlags H w
SetDocString H s
SetHelpContext H l
SetVersion H w w
AddRefTypeInfo X l l
AddFuncDesc X w l
AddImplType H w l
SetImplTypeFlags H w i
SetAlignment H w
SetSchema H s
AddVarDesc X w l
SetFuncAndParamNames X w l w
SetVarName H w s
SetTypeDescAlias X l
DefineFuncAsDllEntry H w s s
SetFuncDocString H w s
SetVarDocString H w s
SetFuncHelpContext H w l
SetVarHelpContext H w l
SetMops H w bstr
SetTypeIdldesc X l
LayOut H

iface ICreateTypeLib IUnknown 00020406-0000-0000-C000-000000000046
CreateTypeInfo H s w O:ICreateTypeInfo
SetName H s
SetVersion H w w
SetGuid H G
SetDocString H s
SetHelpFileName H s
SetHelpContext H l
SetLcid H l
SetLibFlags H w
SaveAllChanges H

iface IErrorInfo IUnknown 1CF2B120-547D-101B-8E65-08002B2BD119
GetGUID H G
GetSource H bstro
GetDescription H bstro
GetHelpFile H bstro
GetHelpContext H p4

iface ICreateErrorInfo IUnknown 22F03340-547D-101B-8E65-08002B2BD119
SetGUID H G
SetSource H s
SetDescription H s
SetHelpFile H s
SetHelpContext H l

iface ISupportErrorInfo IUnknown DF0B3D60-548F-101B-8E65-08002B2BD119
InterfaceSupportsErrorInfo H G
