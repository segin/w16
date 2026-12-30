/**
 * @file nettext.c
 * @brief NET.EXE's texts: help and errors, in w16's words. What scripts look
 * for (error numbers, "Error N:", the short messages) is as with Windows for
 * Workgroups 3.11's.
 */
#include <stddef.h>
#include "net.h"

const char overview[] =
    "NET COMMAND [what it needs] - the network from DOS\n"
    "NET COMMAND /? tells more about one of them.\n"
    "\n"
    "NET CONFIG    this computer's name, user and workgroup\n"
    "NET DIAG      tests the network between two computers\n"
    "NET HELP      this list, a command's help, or what an error number means\n"
    "NET INIT      loads the card's and the protocols' drivers, not bound yet\n"
    "NET LOGOFF    logs off and ends all connections\n"
    "NET LOGON     logs on and brings back the lasting connections\n"
    "NET PASSWORD  changes a password\n"
    "NET PRINT     shows print queues; holds, releases or deletes print jobs\n"
    "NET START     starts the network, or lists what is running\n"
    "NET STOP      stops the network and frees its memory\n"
    "NET TIME      shows another computer's clock, or sets this one by it\n"
    "NET USE       connects a drive or a printer port, ends or lists connections\n"
    "NET VER       which redirector is running\n"
    "NET VIEW      lists computers, or what one of them shares\n";

#define YES "  /YES          asks nothing; every question is answered with its usual answer\n"

const struct topic topics[] = {
    { "CONFIG",
      "Shows this computer's name, its user, the versions, the network's directory and the workgroup.\n"
      "\n"
      "NET CONFIG [/YES]\n"
      "\n" YES },
    { "DIAGNOSTICS",
      "Tests the network between two computers, or shows what a computer's network adapter has counted.\n"
      "\n"
      "NET DIAGNOSTICS [/NAMES | /STATUS]\n"
      "\n"
      "  /NAMES        asks for the names of the computers\n"
      "  /STATUS       asks for the computer whose adapter is to be shown\n" },
    { "HELP",
      "Shows help for a command, or what an error number means.\n"
      "\n"
      "NET HELP [command]\n"
      "NET HELP number\n"
      "NET command /?\n"
      "\n"
      "  command       the word after NET: NET HELP VIEW is about NET VIEW\n"
      "  number        the number in a message such as \"Error 53\"\n" },
    { "INITIALIZE",
      "Loads the drivers of the network adapter and of the protocols without binding them to each other, "
      "so that somebody else's protocol can be loaded in between. NET START NETBIND binds them then.\n"
      "\n"
      "NET INITIALIZE [/DYNAMIC] [/VERBOSE]\n"
      "\n"
      "  /DYNAMIC      protocols can be unbound again; this takes more memory\n"
      "  /VERBOSE      tells of each driver as it is loaded\n" },
    { "LOGOFF",
      "Logs off: all connections of this computer to others end.\n"
      "\n"
      "NET LOGOFF [/YES]\n"
      "\n" YES },
    { "LOGON",
      "Tells the network who is at this computer, and connects what was to be connected at every logon.\n"
      "\n"
      "NET LOGON [user [password | ?]] [/DOMAIN:name] [/SAVEPW:NO] [/DISCONNECTED] [/YES]\n"
      "\n"
      "  user          the name, 20 characters at most\n"
      "  password      14 characters at most\n"
      "  ?             asks for the password, even with /YES\n"
      "  /DOMAIN       logs on to this domain, not only to the workgroup\n"
      "  /SAVEPW:NO    does not offer to make a list of passwords\n"
      "  /DISCONNECTED lasting connections are made when they are first used\n" YES
      "\n"
      "What is not given is asked for.\n" },
    { "PASSWORD",
      "Changes the password of your list of passwords, or that on a server or in a domain.\n"
      "\n"
      "NET PASSWORD [old [new]]\n"
      "NET PASSWORD \\\\computer | /DOMAIN:name [user [old [new]]]\n"
      "\n"
      "  old           the password until now\n"
      "  new           the one from now on, 14 characters at most\n"
      "  computer      the server\n"
      "  /DOMAIN       the domain\n"
      "  user          the name you have there\n"
      "\n"
      "What is not given, or is *, is asked for.\n" },
    { "PRINT",
      "Shows what waits at a shared printer, or changes one of the print jobs there.\n"
      "\n"
      "NET PRINT \\\\computer[\\printer] | port [/YES]\n"
      "NET PRINT \\\\computer | port job [/PAUSE | /RESUME | /DELETE] [/YES]\n"
      "\n"
      "  computer      without a printer: all that it shares\n"
      "  port          a port (LPT1) that is connected to a shared printer\n"
      "  job           the job's number in the list\n"
      "  /PAUSE        holds the job\n"
      "  /RESUME       lets it go on\n"
      "  /DELETE       takes it out of the queue\n" YES },
    { "START",
      "Starts the network, or a part of it. Not from a DOS session in Windows.\n"
      "\n"
      "NET START [BASIC | FULL | WORKSTATION | NETBEUI | NETBIND | POPUP]\n"
      "          [/NOHIGH] [/VERBOSE] [/YES]\n"
      "NET START /LIST\n"
      "\n"
      "  BASIC         the small redirector: drives and printers\n"
      "  FULL          the large one: named pipes, mailslots and domains, too\n"
      "  WORKSTATION   the one of the two that SYSTEM.INI names\n"
      "  NETBEUI       the NetBEUI protocol\n"
      "  NETBIND       binds the drivers that are loaded\n"
      "  POPUP         the window that a key brings up\n"
      "  /LIST         lists what is running\n"
      "  /NOHIGH       loads nothing into upper memory\n"
      "  /VERBOSE      tells of each driver as it is loaded\n" YES
      "\n"
      "NET START alone starts what SYSTEM.INI says. If that is nothing, it does nothing: Windows then has network drivers of its own.\n" },
    { "STOP",
      "Stops the network, or a part of it, and frees its memory. Connections end. Not from a DOS session in Windows.\n"
      "\n"
      "NET STOP [BASIC | FULL | WORKSTATION | NETBEUI | POPUP] [/YES]\n"
      "\n"
      "  (the parts are those of NET START; without one, all of them)\n" YES },
    { "TIME",
      "Shows the time of another computer, or sets this one's clock by it.\n"
      "\n"
      "NET TIME [\\\\computer | /WORKGROUP:name] [/SET] [/YES]\n"
      "\n"
      "  computer      the one whose clock is asked\n"
      "  /WORKGROUP    the first time server found in that workgroup;\n"
      "                without either, in this computer's own\n"
      "  /SET          sets this computer's clock\n" YES },
    { "USE",
      "Connects a drive letter or a printer port to what another computer shares, ends a connection, or lists them all.\n"
      "\n"
      "NET USE\n"
      "NET USE [drive: | *] \\\\computer\\directory [password | ?] [options]\n"
      "NET USE port: \\\\computer\\printer [password | ?] [options]\n"
      "NET USE drive: | port: | \\\\computer\\name | * /DELETE [/YES]\n"
      "NET USE drive: | * /HOME\n"
      "NET USE /PERSISTENT:YES | NO | LIST | SAVE | CLEAR\n"
      "\n"
      "  *             the next free drive; with /DELETE, all connections\n"
      "  port          LPT1, LPT2 and so on\n"
      "  ?             asks for the password\n"
      "  /PERSISTENT   with a connection: it comes back at the next logon, or not.\n"
      "                Alone:\n"
      "                YES, NO   whether new connections do from now on\n"
      "                LIST      lists those that come back\n"
      "                SAVE      all there are now come back\n"
      "                CLEAR     none comes back\n"
      "  /SAVEPW:NO    the password is not kept in your list of passwords\n"
      "  /HOME         connects the home directory your account in the domain names\n"
      "  /DELETE       ends the connection\n"
      "  /NO           every question is answered with no\n" YES },
    { "VERSION",
      "Shows which redirector is running, and the version.\n"
      "\n"
      "NET VERSION\n" },
    { "VIEW",
      "Lists the computers of a workgroup, or what one computer shares.\n"
      "\n"
      "NET VIEW [\\\\computer | /WORKGROUP:name] [/YES]\n"
      "\n"
      "  computer      what this one shares\n"
      "  /WORKGROUP    the computers of this workgroup; without either, of this one's\n" YES },
    { NULL, NULL }
};

const struct error errors[] = {
    { 2, "The file could not be found.", "The name is wrong, or the file is in another directory." },
    { 3, "The path could not be found.", "A directory in the name does not exist." },
    { 4, "There are too many open files.", "Raise FILES= in CONFIG.SYS, or close programs." },
    { 5, "Access has been denied.", "The share is read-only, the file is, or another user may do this and you may not. Look at the password you connected with." },
    { 8, "There is not enough memory available.", "Load fewer resident programs, or more of them into upper memory." },
    { 15, "The drive letter is not valid.", "Raise LASTDRIVE= in CONFIG.SYS if the letter is past the last one." },
    { 32, "The file is being used by another program or computer.", "Try again when it is closed there." },
    { 50, "The network request is not supported.", "The redirector that is running, or the other computer, does not know this function. NET START FULL starts the larger redirector." },
    { 51, "The remote computer is not available.", "It is off, or its file sharing is. Try again later." },
    { 52, "A computer with this name is already on the network.", "Give this one another name (computername= in SYSTEM.INI)." },
    { 53, "The computer name specified in the network path cannot be located.", "The name is wrong, the computer is off, or it uses another protocol than this one. NET VIEW lists those there are." },
    { 54, "The network is busy.", "Try again later." },
    { 55, "The network resource is no longer available.", "It is not shared any more, or the computer was switched off." },
    { 56, "Too many network commands are waiting.", "Raise NCBS= in PROTOCOL.INI." },
    { 57, "There is a problem with the network adapter.", "Look at its cable, and at its settings in PROTOCOL.INI." },
    { 58, "The other computer answered with something that cannot be right.", "Try again; its network software may be of another kind." },
    { 59, "An unexpected network error occurred.", "Try again. If it stays, start both computers again." },
    { 64, "The network name was deleted.", "The other computer ended the connection. Connect again." },
    { 65, "Network access has been denied.", "You have no right to this, or the password is wrong." },
    { 66, "The type of the shared resource is not the right one.", "A drive can only be connected to a directory, a port (LPT1) to a printer." },
    { 67, "The network name cannot be found.", "The computer is there, but shares nothing of this name. NET VIEW \\\\computer lists what it shares." },
    { 68, "There are too many names on the network adapter.", "Stop a network program." },
    { 69, "There are too many connections over NetBIOS.", "End connections, or raise SESSIONS= in PROTOCOL.INI." },
    { 70, "Sharing on the other computer is paused.", "Try again when it goes on." },
    { 71, "The other computer has as many connections as it takes.", "Try again later." },
    { 72, "The printer or drive is paused.", "It can go on with NET PRINT, or on the other computer." },
    { 80, "The file exists already.", "Use another name." },
    { 85, "The local device name is already in use.", "End its connection first (NET USE ... /DELETE), or take another letter." },
    { 86, "The password is not correct.", "Type it again. Some servers tell capital and small letters apart." },
    { 87, "A parameter is not correct.", NULL },
    { 2102, "The workstation driver is not installed.", "NET START starts it." },
    { 2106, "This cannot be done with a computer's own resources.", "Use the directory itself, without the network." },
    { 2138, "The workstation service has not been started.", "NET START starts it." },
    { 2141, "The server is not configured for transactions.", "The other computer does not share IPC$, so it cannot be asked for lists." },
    { ERR_NO_QUEUE, "The printer queue does not exist.", "NET PRINT \\\\computer lists its queues." },
    { ERR_NO_JOB, "The print job does not exist.", "It is printed already, or the number is another. NET PRINT \\\\computer lists the jobs." },
    { 2182, "The requested service has already been started.", "NET START /LIST shows what is running." },
    { 2183, "The default network services have already been started.", "NET START /LIST shows what is running." },
    { 2184, "The service has not been started.", "NET START /LIST shows what is running." },
    { 2185, "The service name is invalid.", "NET START /? lists the names." },
    { 2191, "You cannot stop the service you specified at this time.", "Drivers that are bound stay until the computer is started again; a service that others need stays until they are stopped." },
    { 2202, "The user name is not valid.", "It has 1 to 20 characters, and none of \" / \\ [ ] : | < > + = ; , ? *" },
    { 2203, "The password is not valid.", "It has 14 characters at most." },
    { 2453, "No computer of the domain has answered.", "Look at the domain's name, and at whether its server is running." },
    { 2221, "The user name could not be found.", NULL },
    { ERR_NO_CONNECTION, "The connection cannot be found.", "The drive, port or name is not connected. NET USE lists the connections." },
    { 2401, "There are open files on the connection.", "Close them, or let the connection end nevertheless." },
    { 2404, "The device is being used by an active process.", "Another program works on this drive. End it first." },
    { ERR_NO_WORKSTATION, "The workstation service has not been started.", "NET START BASIC or NET START FULL starts it, and Windows its own." },
    { ERR_ONLY_FULL, "Only the full redirector can do this.", "NET START FULL starts it. With the small one a connection needs a drive or a port." },
    { ERR_IN_WINDOWS, "Services cannot be started or stopped from a DOS session in Windows.", "Leave Windows first." },
    { ERR_NO_NETWORK, "There is no network for DOS on this computer.", "Windows has network drivers of its own and needs none of DOS's. For a network without Windows, Microsoft's NET.EXE is started when it is beside this one, under the name NETMS.EXE." },
    { ERR_NOT_LOGGED_ON, "You are not currently logged on.", "NET LOGON logs you on." },
    { ERR_NO_MATCH, "The passwords do not match.", "Type the same one twice." },
    { ERR_NO_ANSWER, "No valid response was provided.", "Answer with Y or N." },
    { ERR_NO_TIME, "Unable to locate a time-server.", "Name a computer: NET TIME \\\\computer." },
    { ERR_NO_DRIVES, "There are no more drives available.", "End a connection, or raise LASTDRIVE= in CONFIG.SYS." },
    { ERR_NO_IFSHLP, "The IFSHLP.SYS driver is not installed.", "CONFIG.SYS needs DEVICE=C:\\W16\\IFSHLP.SYS, with the directory it is in." },
    { ERR_NO_NDISHLP, "The NDISHLP.SYS driver is not installed.", "SYSTEM.INI needs it in [network drivers] transport=." },
    { 6118, "The list of servers for this workgroup is not currently available.", "No computer keeps it now, or it is still being made. Try again in some minutes." },
    { 7201, "This is not a list of passwords.", "The file SYSTEM.INI names in [Password Lists] is something else. Take the line out; NET LOGON makes a new list." },
    { 7207, "The list of passwords is damaged.", "Delete the file (SYSTEM.INI names it in [Password Lists]); NET LOGON makes a new one. The passwords in it are lost." },
    { 7210, "There is no list of passwords.", "NET LOGON makes one." },
    { 7212, "The list of passwords is full.", NULL },
    { 7213, "No name is left for a new list of passwords.", "Delete old ones (*.PWL)." },
    { ERR_DRIVER, "The driver could not be installed.", "It found no card, or its settings in PROTOCOL.INI are wrong." },
    { ERR_BLOCK_DRIVER, "A disk's driver can only be loaded in CONFIG.SYS.", NULL },
    { ERR_NO_ADAPTER, "No driver of a network card could be loaded.", "SYSTEM.INI names them in [network drivers] netcard=, PROTOCOL.INI has their settings." },
    { ERR_NO_TRANSPORT, "A protocol's driver could not be loaded.", "SYSTEM.INI names them in [network drivers] transport=." },
    { ERR_NO_NETBIOS, "There is no NetBIOS on this computer.", "NET START NETBEUI starts one, if NETBEUI.EXE is there; IPX programs may bring another." },
    { ERR_NETBEUI_USED, "You must stop the workstation and the server to unload NetBEUI.", "NET STOP stops all, in the right order." },
    { ERR_NO_DOMAIN, "A domain cannot check the logon: the small redirector is running.", "NET START FULL starts the one that can." },
    { ERR_SHORT_PASSWORD, "The password is too short for this computer's rules.", "The administrator has set how long it must be." },
    { ERR_PLAIN_PASSWORD, "This computer's rules want both letters and digits in a password.", NULL },
    { ERR_BAD_RULES, "WFWSYS.CFG is damaged, or is another computer's.", "It holds the administrator's rules. Ask the administrator, or run Setup again." },
    { 0, NULL, NULL }
};
