#!/usr/bin/env bash
# Copyright (C) 2026 AlgoX2 Corp
#
# License: Apache
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

# Check that AWS can start every machine a deploy makes, before Terraform
# makes or resizes one.  EC2 checks capacity only when an instance starts, and
# a resize stops the instance first, so a type with no capacity leaves the
# machine stopped.
#
# A machine of the cluster that already runs at its type in the zone holds its
# capacity, and the script reserves only the rest.
#
# The deploy puts its machines in a placement group with the precision-time
# strategy, on hardware with the AWS PTP clock, and such hardware is scarcer
# than the zone's.  So for each zone the script makes a throwaway group of that
# strategy and reserves in it as many instances of each type as the cluster
# file and the bench file name.  AWS refuses a type with no PTP support, or
# with no free PTP hardware.  The script cancels every reservation at once and
# deletes the group; a reservation costs the seconds it lasts at the
# on-demand price.
#
# The script frees what it made on every exit, an interrupt included, and
# names any reservation it could not cancel.  Each reservation also ends by
# itself an hour after it was made, so one that nothing cancels stops billing
# then.
#
#   x2sdk/conf/terraform/capacity.sh <cluster> [<bench>] [<zone>]
#
# With no zone, it checks every zone of the region, and prints the zones that
# can start every machine.  The region is AWS_REGION, or us-east-1.  It reads
# the files with python3 and PyYAML, which Ansible needs too.
set -u
cluster=${1:?usage: capacity.sh <cluster> [<bench>] [<zone>]}
bench=${2:-}
zone=${3:-}
region=${AWS_REGION:-us-east-1}
conf=$(dirname "$0")/..

# The machines of one file: once per host, the host's own hostsize, else the
# file's.
machines() {
    python3 -c 'import sys, yaml
d = yaml.safe_load(open(sys.argv[1]))
for h in d.get("hosts") or []:
    print(h.get("hostsize", d["hostsize"]))' "$1"
}

# the reservations and the group of the zone being checked, which free()
# releases
ids=""
pg=""
nleak=0

# Cancel every reservation in ids and delete the group pg.  Name each
# reservation that would not cancel, with the command that cancels it.
free() {
    local id
    for id in $ids; do
        if ! aws ec2 cancel-capacity-reservation --region "$region" --capacity-reservation-id "$id" > /dev/null; then
            echo "capacity.sh: reservation $id is still active; cancel it: aws ec2 cancel-capacity-reservation --region $region --capacity-reservation-id $id" >&2
            nleak=$((nleak + 1))
        fi
    done
    ids=""
    # a canceled reservation holds the group for some seconds
    if [ -n "$pg" ]; then
        for i in $(seq 1 30); do
            aws ec2 delete-placement-group --region "$region" --group-name "$pg" 2> /dev/null && break
            sleep 5
        done
    fi
    pg=""
}
trap 'free; exit 1' INT TERM HUP
trap free EXIT

need=$(machines "$conf/cluster/$cluster.yaml") || exit 1
if [ -n "$bench" ]; then
    need="$need
$(machines "$conf/bench/$bench.yaml")" || exit 1
fi
# type and count, one pair per line
counts=$(echo "$need" | grep . | sort | uniq -c | awk '{print $2, $1}')

if [ -n "$zone" ]; then
    zones=$zone
else
    zones=$(aws ec2 describe-availability-zones --region "$region" --query 'AvailabilityZones[?State==`available`].ZoneName' --output text)
fi
until=$(python3 -c 'import datetime; print((datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(hours=1)).strftime("%Y-%m-%dT%H:%M:%SZ"))')

good=""
for z in $zones; do
    pg=x2-capacity-$$-$z
    arn=$(aws ec2 create-placement-group --region "$region" --group-name "$pg" --strategy precision-time \
              --tag-specifications "ResourceType=placement-group,Tags=[{Key=Name,Value=$cluster.capacity}]" \
              --query 'PlacementGroup.GroupArn' --output text)
    ok=1
    while read -r t want; do
        # a machine of the cluster that already runs at its type holds its
        # capacity, so only the rest need reserving
        have=$(aws ec2 describe-instances --region "$region" --filters "Name=tag:Name,Values=$cluster.*" \
                   "Name=instance-type,Values=$t" "Name=availability-zone,Values=$z" "Name=instance-state-name,Values=running,pending" \
                   --query 'length(Reservations[].Instances[])' --output text)
        n=$((want - have))
        if [ $n -le 0 ]; then
            echo "$z  $want x $t  running"
            continue
        fi
        out=$(aws ec2 create-capacity-reservation --region "$region" --instance-type "$t" --instance-platform Linux/UNIX \
                  --availability-zone "$z" --instance-count "$n" --instance-match-criteria targeted \
                  --end-date-type limited --end-date "$until" \
                  --placement-group-arn "$arn" \
                  --tag-specifications "ResourceType=capacity-reservation,Tags=[{Key=Name,Value=$cluster.capacity}]" \
                  --query 'CapacityReservation.CapacityReservationId' --output text 2>&1)
        if [ "${out#cr-}" != "$out" ]; then
            ids="$ids $out"
            echo "$z  $n x $t  can start"
        else
            echo "$z  $n x $t  refused: ${out##*: }"
            ok=0
        fi
    done <<< "$counts"
    free
    if [ $ok = 1 ]; then
        good="$good $z"
    fi
done
echo "zones that can start every machine:${good:- none}"
[ -n "$good" ] && [ $nleak = 0 ]
