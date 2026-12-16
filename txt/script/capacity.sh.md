## x2sdk/conf/tofu/capacity.sh - Check that AWS can start every machine of a sample cluster, before OpenTofu makes them


### Description
<a href="#description"></a>
Before OpenTofu makes the machines of a sample cluster and its bench file, the
script finds the zones where AWS can start them all.  For each zone it makes
the pair of placement groups the deploy uses, a cluster group inside a
precision-time group, reserves every machine in the cluster group, then
cancels the reservations and deletes both groups.  It prints one line per type
and zone, then the zones that can start every machine.  `x2sdk-deploy` runs
it, and the deployment guide
[/txt/x2sdk/guides/deploy.md](/txt/x2sdk/guides/deploy.md#make-the-ssh-key-and-check-the-capacity) shows how to run
it by hand and how to read its output.
[Sizing a cluster](/txt/x2sdk/guides/sizing.md) gives how to pick the instance
types the script checks.
