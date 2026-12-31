package dev.cclash.android.vpn;

import android.os.Bundle;
import android.os.ParcelFileDescriptor;

oneway interface IVpnConfig {
    void reconfigure(in Bundle options, in ParcelFileDescriptor yaml);
}
