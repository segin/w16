; cardlink.inc - the links of a network card's driver to NDIS.386 (card.c)

; NDIS (device 28h)
        VXDCALL _ndis_version, 28h, 0
        VXDCALLC _nd_open_config, 28h, 5, 3
        VXDCALLC _nd_read_config, 28h, 6, 5
        VXDCALLC _nd_close_config, 28h, 7, 1
        VXDCALLC _nd_alloc, 28h, 0Ah, 4
        VXDCALLC _nd_free, 28h, 0Bh, 3
        VXDCALLC _nd_set_timer, 28h, 0Ch, 2
        VXDCALLC _nd_cancel_timer, 28h, 0Dh, 2
        VXDCALLC _nd_stall, 28h, 0Eh, 1
        VXDCALLC _nd_interrupt, 28h, 0Fh, 10
        VXDCALLC _nd_no_interrupt, 28h, 10h, 1
        VXDCALLC _nd_wrapper, 28h, 31h, 4
        VXDCALLC _nd_register_mac, 28h, 33h, 6
        VXDCALLC _nd_register_adapter, 28h, 35h, 6
        VXDCALLC _nd_deregister_adapter, 28h, 36h, 1
        VXDCALLC _nd_sent, 28h, 39h, 3
        VXDCALLC _nd_receive, 28h, 3Dh, 8
        VXDCALLC _nd_received, 28h, 3Eh, 1
        VXDCALLC _nd_status, 28h, 3Fh, 4
        VXDCALLC _nd_status_done, 28h, 40h, 1
        VXDCALLC _nd_network_address, 28h, 44h, 4
        VXDCALLC _nd_log, 28h, 45h, 4
