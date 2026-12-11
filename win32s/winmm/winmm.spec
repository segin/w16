# winmm.spec - w16's WINMM.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a): Windows 3.1's MMSYSTEM.DLL (and USER's
# installable drivers); the rest in winmm.c. Win32s 1.30c's functions
# and stubs: W32ALL (W32ALL_LIBS) on 3.1.

module MMSYSTEM
mmsystemGetVersion  w0 MMSYSTEMGETVERSION
timeGetTime         l0 TIMEGETTIME
timeBeginPeriod     w0 TIMEBEGINPERIOD w
timeEndPeriod       w0 TIMEENDPERIOD w
waveOutGetNumDevs   w0 WAVEOUTGETNUMDEVS
waveInGetNumDevs    w0 WAVEINGETNUMDEVS
midiOutGetNumDevs   w0 MIDIOUTGETNUMDEVS
midiInGetNumDevs    w0 MIDIINGETNUMDEVS
auxGetNumDevs       w0 AUXGETNUMDEVS
joyGetNumDevs       w0 JOYGETNUMDEVS
waveOutGetErrorTextA w0 WAVEOUTGETERRORTEXT w b@2 w
waveInGetErrorTextA w0 WAVEINGETERRORTEXT w b@2 w
midiOutGetErrorTextA w0 MIDIOUTGETERRORTEXT w b@2 w
midiInGetErrorTextA w0 MIDIINGETERRORTEXT w b@2 w
mciGetErrorStringA  w0 MCIGETERRORSTRING l b@2 w
mciSendStringA      l0 MCISENDSTRING s b@2 w w
mciGetDeviceIDA     w0 MCIGETDEVICEID s
mciGetDeviceIDFromElementIDA w0 MCIGETDEVICEIDFROMELEMENTID l s
mciExecute          w0 MCIEXECUTE s
mciGetCreatorTask   w0 MCIGETCREATORTASK w
waveOutClose        w0 WAVEOUTCLOSE w
waveOutPause        w0 WAVEOUTPAUSE w
waveOutRestart      w0 WAVEOUTRESTART w
waveOutReset        w0 WAVEOUTRESET w
waveOutBreakLoop    w0 WAVEOUTBREAKLOOP w
waveOutGetVolume    w0 WAVEOUTGETVOLUME w b4
waveOutSetVolume    w0 WAVEOUTSETVOLUME w l
waveOutGetPitch     w0 WAVEOUTGETPITCH w b4
waveOutSetPitch     w0 WAVEOUTSETPITCH w l
waveOutGetPlaybackRate w0 WAVEOUTGETPLAYBACKRATE w b4
waveOutSetPlaybackRate w0 WAVEOUTSETPLAYBACKRATE w l
waveOutMessage      l0 WAVEOUTMESSAGE w w l l
waveInClose         w0 WAVEINCLOSE w
waveInStart         w0 WAVEINSTART w
waveInStop          w0 WAVEINSTOP w
waveInReset         w0 WAVEINRESET w
waveInMessage       l0 WAVEINMESSAGE w w l l
midiOutClose        w0 MIDIOUTCLOSE w
midiOutReset        w0 MIDIOUTRESET w
midiOutShortMsg     w0 MIDIOUTSHORTMSG w l
midiOutGetVolume    w0 MIDIOUTGETVOLUME w b4
midiOutSetVolume    w0 MIDIOUTSETVOLUME w l
midiOutCachePatches w0 MIDIOUTCACHEPATCHES w w b256 w
midiOutCacheDrumPatches w0 MIDIOUTCACHEDRUMPATCHES w w b256 w
midiOutMessage      l0 MIDIOUTMESSAGE w w l l
midiInClose         w0 MIDIINCLOSE w
midiInStart         w0 MIDIINSTART w
midiInStop          w0 MIDIINSTOP w
midiInReset         w0 MIDIINRESET w
midiInMessage       l0 MIDIINMESSAGE w w l l
auxGetVolume        w0 AUXGETVOLUME w b4
auxSetVolume        w0 AUXSETVOLUME w l
auxOutMessage       l0 AUXOUTMESSAGE w w l l
joySetThreshold     w0 JOYSETTHRESHOLD w w
joySetCapture       w0 JOYSETCAPTURE w w w w
joyReleaseCapture   w0 JOYRELEASECAPTURE w
mmioStringToFOURCCA l0 MMIOSTRINGTOFOURCC b4 w   # (four bytes read, whatever they are)
mmioClose           w0 MMIOCLOSE w w
mmioRead            l0 MMIOREAD w b@2 l
mmioWrite           l0 MMIOWRITE w b@2 l
mmioSeek            l0 MMIOSEEK w l w
mmioFlush           w0 MMIOFLUSH w w
mmioDescend         w0 MMIODESCEND w b20 b20 w
mmioAscend          w0 MMIOASCEND w b20 w
mmioCreateChunk     w0 MMIOCREATECHUNK w b20 w
mmioSendMessage     l0 MMIOSENDMESSAGE w w l l
local sndPlaySoundA
local PlaySoundA
local timeGetDevCaps
local timeGetSystemTime
local timeSetEvent
local timeKillEvent
local waveOutGetDevCapsA
local waveOutOpen
local waveOutPrepareHeader
local waveOutUnprepareHeader
local waveOutWrite
local waveOutGetPosition
local waveOutGetID
local waveInGetDevCapsA
local waveInOpen
local waveInPrepareHeader
local waveInUnprepareHeader
local waveInAddBuffer
local waveInGetPosition
local waveInGetID
local midiOutGetDevCapsA
local midiOutOpen
local midiOutPrepareHeader
local midiOutUnprepareHeader
local midiOutLongMsg
local midiOutGetID
local midiInGetDevCapsA
local midiInOpen
local midiInPrepareHeader
local midiInUnprepareHeader
local midiInAddBuffer
local midiInGetID
local auxGetDevCapsA
local joyGetDevCapsA
local joyGetPos
local joyGetThreshold
local mciSendCommandA
local mciGetYieldProc
local mciSetYieldProc
local mmioOpenA
local mmioGetInfo
local mmioSetInfo
local mmioSetBuffer
local mmioAdvance
local mmioRenameA
local mmioInstallIOProcA
local OpenDriver
local CloseDriver
local SendDriverMessage
local DefDriverProc
local DrvGetModuleHandle
# the wide-character ones Win32s has (ANSI underneath)
local auxGetDevCapsW
local joyGetDevCapsW
local mciGetDeviceIDW
local mciGetDeviceIDFromElementIDW
local mciGetErrorStringW
local mciSendCommandW
local mciSendStringW
local midiInGetDevCapsW
local midiInGetErrorTextW
local midiOutGetDevCapsW
local midiOutGetErrorTextW
local mmioInstallIOProcW
local mmioOpenW
local mmioRenameW
local mmioStringToFOURCCW
local PlaySoundW
local sndPlaySoundW
local waveInGetDevCapsW
local waveInGetErrorTextW
local waveOutGetDevCapsW
local waveOutGetErrorTextW

# ---- Win32s's own stubs (last error 78h) ----
stub GetDriverModuleHandle
stub joyGetPosEx
stub midiConnect
stub midiDisconnect
stub midiStreamClose
stub midiStreamOpen
stub midiStreamOut
stub midiStreamPause
stub midiStreamPosition
stub midiStreamProperty
stub midiStreamRestart
stub midiStreamStop
stub mixerClose
stub mixerGetControlDetailsA
stub mixerGetControlDetailsW
stub mixerGetDevCapsA
stub mixerGetDevCapsW
stub mixerGetID
stub mixerGetLineControlsA
stub mixerGetLineControlsW
stub mixerGetLineInfoA
stub mixerGetLineInfoW
stub mixerGetNumDevs
stub mixerMessage
stub mixerOpen
stub mixerSetControlDetails
