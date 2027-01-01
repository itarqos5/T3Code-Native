//go:build android

// On a phone this same program is packed into T3 Native Connect and run by it. Android no
// longer lets an app list network interfaces the usual way, so Tailscale is given another.

package main

import (
	"github.com/wlynxg/anet"
	"tailscale.com/net/netmon"
)

func init() {
	netmon.RegisterInterfaceGetter(func() ([]netmon.Interface, error) {
		found, err := anet.Interfaces()
		if err != nil {
			return nil, err
		}
		out := make([]netmon.Interface, 0, len(found))
		for i := range found {
			addresses, err := anet.InterfaceAddrsByInterface(&found[i])
			if err != nil {
				continue
			}
			out = append(out, netmon.Interface{Interface: &found[i], AltAddrs: addresses})
		}
		return out, nil
	})
}
