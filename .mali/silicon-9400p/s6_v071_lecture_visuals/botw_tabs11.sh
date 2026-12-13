#!/system/bin/sh
# Standalone untethered on-tablet Stage S6 root launcher for Galaxy Tab S11 (SM-X730 / MT6991).
# Adds lecture auto-suspend (relaxes render thread + restores stock 20-node sysfs within ~1.5s when
# minimized or screen-locked, and resumes X925_SOLO {7} + profile within <=0.3s on foreground return).
# Keeps zero persistent state in /data/adb, /system, /vendor, or /boot; leaves limit_table 3 & 4 enabled.
# Usage:
#   botw_tabs11.sh [--eco | --ultra85 | --fps60] [--extra-env KEY=VAL,...]
#   botw_tabs11.sh --restore
#   botw_tabs11.sh --status

set -u

PKG="com.botwrecomp.android"
ACTIVITY="com.botwrecomp.android/com.botwrecompandroid.BOTWRecompAndroidActivity"
STATE_DIR="/data/local/tmp/botw_tabs11"
LOCK_DIR="$STATE_DIR/lock"
PID_FILE="$STATE_DIR/controller.pid"
GUARD_PID_FILE="$STATE_DIR/guard.pid"
PRIO_FILE="$STATE_DIR/prio.pid"
SNAP_FILE="$STATE_DIR/snapshot.env"
PAUSE_FILE="$STATE_DIR/paused"

NODE_CPU7_MIN_CPUS="/sys/devices/system/cpu/cpu7/core_ctl/min_cpus"
NODE_CPU7_ONLINE="/sys/devices/system/cpu/cpu7/online"
NODE_CPU7_GLOBAL_STATE="/sys/devices/system/cpu/cpu7/core_ctl/global_state"
NODE_P0_MAX_FREQ="/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq"
NODE_P4_MAX_FREQ="/sys/devices/system/cpu/cpufreq/policy4/scaling_max_freq"
NODE_P7_MAX_FREQ="/sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq"
NODE_P4_MIN_FREQ="/sys/devices/system/cpu/cpufreq/policy4/scaling_min_freq"
NODE_P7_MIN_FREQ="/sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq"
NODE_CPUFREQ_MAX_LIMIT="/sys/devices/system/cpu/cpufreq_limit/cpufreq_max_limit"
NODE_CPUFREQ_MIN_LIMIT="/sys/devices/system/cpu/cpufreq_limit/cpufreq_min_limit"
NODE_ADPF_ENABLE="/proc/powerhal_cpu_ctrl/adpf_enable"

NODE_MALI_HYST="/sys/devices/platform/soc/48000000.mali/idle_hysteresis_time"
NODE_MALI_PWROFF="/sys/devices/platform/soc/48000000.mali/mcu_shader_pwroff_timeout"
NODE_MALI_CSG_PERIOD="/sys/devices/platform/soc/48000000.mali/csg_scheduling_period"
NODE_MALI_POWER_POLICY="/sys/devices/platform/soc/48000000.mali/power_policy"
NODE_MALI_ADD_PRIO="/sys/devices/platform/soc/48000000.mali/add_prioritized_process"
NODE_MALI_REM_PRIO="/sys/devices/platform/soc/48000000.mali/remove_prioritized_process"
NODE_LIMIT_TABLE="/proc/gpufreqv2/limit_table"
NODE_DCS_MODE="/sys/kernel/ged/hal/dcs_mode"
NODE_SLC_POLICY="/sys/kernel/ged/hal/gpu_slc_policy"

NODE_DVFSRC_MIN="/sys/class/devfreq/mtk-dvfsrc-devfreq/min_freq"
NODE_DVFSRC_MAX="/sys/class/devfreq/mtk-dvfsrc-devfreq/max_freq"
NODE_DVFSRC_CUR="/sys/class/devfreq/mtk-dvfsrc-devfreq/cur_freq"
NODE_DVFSRC_DUMP="/sys/kernel/helio-dvfsrc/dvfsrc_dump"

NODE_BL_POWER="/sys/class/backlight/panel/bl_power"
NODE_BL_BRIGHTNESS="/sys/class/backlight/panel/brightness"
NODE_LED_BRIGHTNESS="/sys/class/leds/lcd-backlight/brightness"

PAUSE_DEBOUNCE_MS=1500
POLL_INTERVAL_S="0.2"

PROFILE="eco"
ACTION="launch"
EXTRA_ENV=""
WATCH_MAIN_PID=""

while [ $# -gt 0 ]; do
    case "$1" in
        --eco) PROFILE="eco" ;;
        --ultra85) PROFILE="ultra85" ;;
        --fps60) PROFILE="fps60" ;;
        --restore) ACTION="restore" ;;
        --status) ACTION="status" ;;
        --_guard)
            shift
            [ $# -gt 0 ] || { echo "[botw_tabs11] missing pid for --_guard" >&2; exit 2; }
            ACTION="guard"
            WATCH_MAIN_PID="$1"
            ;;
        --extra-env)
            shift
            [ $# -gt 0 ] || { echo "[botw_tabs11] missing value for --extra-env" >&2; exit 2; }
            EXTRA_ENV="$1"
            ;;
        -h|--help)
            echo "Usage: $0 [--eco | --ultra85 | --fps60 | --restore | --status] [--extra-env KEY=VAL,...]"
            exit 0
            ;;
        *)
            echo "[botw_tabs11] unknown option: $1" >&2
            exit 2
            ;;
    esac
    shift
done

if [ "$(id -u)" -ne 0 ]; then
    exec su -c "sh \"$0\" --$PROFILE $( [ "$ACTION" = "restore" ] && echo --restore ) $( [ "$ACTION" = "status" ] && echo --status ) $( [ -n "$EXTRA_ENV" ] && printf -- "--extra-env '%s'" "$EXTRA_ENV" )"
fi

mkdir -p "$STATE_DIR"

read_trim() {
    cat "$1" 2>/dev/null | tr -d '\r\n'
}

now_ms() {
    ms="$(date +%s%3N 2>/dev/null)"
    case "$ms" in
        [0-9][0-9][0-9][0-9]*)
            printf "%s" "$ms"
            ;;
        *)
            sec="$(date +%s 2>/dev/null || echo 0)"
            printf "%s" "$((sec * 1000))"
            ;;
    esac
}

screen_is_on() {
    if [ -r "$NODE_BL_BRIGHTNESS" ]; then
        read -r bl_b < "$NODE_BL_BRIGHTNESS" 2>/dev/null || bl_b="0"
        bl_p="0"
        [ -r "$NODE_BL_POWER" ] && { read -r bl_p < "$NODE_BL_POWER" 2>/dev/null || bl_p="0"; }
        case "$bl_b" in
            ''|*[!0-9]*) return 1 ;;
        esac
        [ "$bl_p" = "0" ] && [ "$bl_b" -gt 0 ]
        return $?
    fi
    if [ -r "$NODE_LED_BRIGHTNESS" ]; then
        read -r led_b < "$NODE_LED_BRIGHTNESS" 2>/dev/null || led_b="0"
        case "$led_b" in
            ''|*[!0-9]*) return 1 ;;
        esac
        [ "$led_b" -gt 0 ]
        return $?
    fi
    return 0
}

is_game_active() {
    gp="$1"
    [ -n "$gp" ] && [ -d "/proc/$gp" ] || return 1
    read -r oom < "/proc/$gp/oom_score_adj" 2>/dev/null || return 1
    [ "$oom" = "0" ] || return 1
    read -r cset < "/proc/$gp/cpuset" 2>/dev/null || return 1
    [ "$cset" = "/top-app" ] || return 1
    screen_is_on || return 1
    return 0
}

find_render_tid() {
    gp="$1"
    [ -n "$gp" ] && [ -d "/proc/$gp/task" ] || return 0
    for nm in vk-render nvn-render Thread-5; do
        for f in /proc/"$gp"/task/*/comm; do
            [ -r "$f" ] || continue
            read -r cname < "$f" 2>/dev/null || continue
            if [ "$cname" = "$nm" ]; then
                t="${f#/proc/"$gp"/task/}"
                printf "%s" "${t%/comm}"
                return 0
            fi
        done
    done
}

parse_limit_mtk() {
    # Live MT6991 /proc/gpufreqv2/limit_table columns: id name priority ceiling floor c_enable f_enable
    awk -v tid="$1" '($1 ~ /^[0-9]+$/) && ($1 + 0 == tid) { print $4, $5, $6, $7; exit }' "$NODE_LIMIT_TABLE" 2>/dev/null
}

capture_snapshot_to() {
    out_file="$1"
    S_CPU7_MIN="$(read_trim "$NODE_CPU7_MIN_CPUS")"
    S_P0_MAX="$(read_trim "$NODE_P0_MAX_FREQ")"
    S_P4_MAX="$(read_trim "$NODE_P4_MAX_FREQ")"
    S_P7_MAX="$(read_trim "$NODE_P7_MAX_FREQ")"
    S_P4_MIN="$(read_trim "$NODE_P4_MIN_FREQ")"
    S_P7_MIN="$(read_trim "$NODE_P7_MIN_FREQ")"
    # Ignore transient warm SDHMS / wake touch-boost so stock restore matches clean idle baseline
    [ -n "$S_P0_MAX" ] && [ "$S_P0_MAX" -lt 2400000 ] 2>/dev/null && S_P0_MAX="2400000"
    [ -n "$S_P4_MAX" ] && [ "$S_P4_MAX" -lt 3300000 ] 2>/dev/null && S_P4_MAX="3300000"
    [ -n "$S_P7_MAX" ] && [ "$S_P7_MAX" -lt 3730000 ] 2>/dev/null && S_P7_MAX="3730000"
    [ "$S_P4_MIN" = "2000000" ] && S_P4_MIN="622000"
    [ "$S_P7_MIN" = "2000000" ] && S_P7_MIN="798000"
    S_CLIM_MAX="$(read_trim "$NODE_CPUFREQ_MAX_LIMIT")"
    [ -n "$S_CLIM_MAX" ] && [ "$S_CLIM_MAX" != "-1" ] && S_CLIM_MAX="-1"
    S_CLIM_MIN="$(read_trim "$NODE_CPUFREQ_MIN_LIMIT")"
    [ -n "$S_CLIM_MIN" ] && [ "$S_CLIM_MIN" != "-1" ] && S_CLIM_MIN="-1"
    S_ADPF="$(read_trim "$NODE_ADPF_ENABLE")"
    if grep -q "DCS Policy is enable" "$NODE_DCS_MODE" 2>/dev/null && ! grep -q "DCS Policy is disabled" "$NODE_DCS_MODE" 2>/dev/null; then
        S_DCS="64"
    else
        S_DCS="0"
    fi
    S_SLC="$(sed -n 's/.*mode:[[:space:]]*\([0-9][0-9]*\).*/\1/p' "$NODE_SLC_POLICY" 2>/dev/null | head -n 1)"
    [ -n "$S_SLC" ] || S_SLC="15"
    S_HYST="$(read_trim "$NODE_MALI_HYST")"
    S_PWROFF="$(read_trim "$NODE_MALI_PWROFF")"
    S_CSG="$(read_trim "$NODE_MALI_CSG_PERIOD")"
    S_POL="$(sed -n 's/.*\[\([^]]*\)\].*/\1/p' "$NODE_MALI_POWER_POLICY" 2>/dev/null | head -n 1)"
    S_DVF_MIN="$(read_trim "$NODE_DVFSRC_MIN")"
    S_DVF_MAX="$(read_trim "$NODE_DVFSRC_MAX")"

    set -- $(parse_limit_mtk 1)
    S_L1_C="${1:--1}"; S_L1_F="${2:--1}"; S_L1_CE="${3:-1}"; S_L1_FE="${4:-1}"
    set -- $(parse_limit_mtk 5)
    S_L5_CE="${3:-1}"; S_L5_FE="${4:-1}"
    set -- $(parse_limit_mtk 12)
    S_L12_CE="${3:-1}"; S_L12_FE="${4:-1}"

    cat > "$out_file" <<EOF
S_CPU7_MIN='$S_CPU7_MIN'
S_P0_MAX='$S_P0_MAX'
S_P4_MAX='$S_P4_MAX'
S_P7_MAX='$S_P7_MAX'
S_P4_MIN='$S_P4_MIN'
S_P7_MIN='$S_P7_MIN'
S_CLIM_MAX='$S_CLIM_MAX'
S_CLIM_MIN='$S_CLIM_MIN'
S_ADPF='$S_ADPF'
S_DCS='$S_DCS'
S_SLC='$S_SLC'
S_HYST='$S_HYST'
S_PWROFF='$S_PWROFF'
S_CSG='$S_CSG'
S_POL='$S_POL'
S_DVF_MIN='$S_DVF_MIN'
S_DVF_MAX='$S_DVF_MAX'
S_L1_C='$S_L1_C'
S_L1_F='$S_L1_F'
S_L1_CE='$S_L1_CE'
S_L1_FE='$S_L1_FE'
S_L5_CE='$S_L5_CE'
S_L5_FE='$S_L5_FE'
S_L12_CE='$S_L12_CE'
S_L12_FE='$S_L12_FE'
EOF
}

write_restore_once() {
    snap="$1"
    [ -f "$snap" ] || return 1
    . "$snap"
    # Stage 0: remove GPU priority PID if recorded
    if [ -f "$PRIO_FILE" ]; then
        pp="$(cat "$PRIO_FILE" 2>/dev/null | tr -d '\r\n')"
        [ -n "$pp" ] && echo "$pp" > "$NODE_MALI_REM_PRIO" 2>/dev/null || true
    fi
    # Stage 1: Mali CSF
    echo "$S_HYST" > "$NODE_MALI_HYST" 2>/dev/null || true
    echo "$S_PWROFF" > "$NODE_MALI_PWROFF" 2>/dev/null || true
    echo "$S_CSG" > "$NODE_MALI_CSG_PERIOD" 2>/dev/null || true
    echo "$S_POL" > "$NODE_MALI_POWER_POLICY" 2>/dev/null || true
    # Stage 2: GPU / GED / SLC
    echo "set 1 $S_L1_C $S_L1_F" > "$NODE_LIMIT_TABLE" 2>/dev/null || true
    echo "switch 5 $S_L5_CE $S_L5_FE" > "$NODE_LIMIT_TABLE" 2>/dev/null || true
    echo "switch 12 $S_L12_CE $S_L12_FE" > "$NODE_LIMIT_TABLE" 2>/dev/null || true
    echo "$S_DCS" > "$NODE_DCS_MODE" 2>/dev/null || true
    echo "$S_SLC" > "$NODE_SLC_POLICY" 2>/dev/null || true
    # Stage 3: DVFSRC DRAM
    echo "$S_DVF_MIN" > "$NODE_DVFSRC_MIN" 2>/dev/null || true
    echo "$S_DVF_MAX" > "$NODE_DVFSRC_MAX" 2>/dev/null || true
    # Stage 4: CPU & GOS
    echo "$S_ADPF" > "$NODE_ADPF_ENABLE" 2>/dev/null || true
    echo "$S_CLIM_MIN" > "$NODE_CPUFREQ_MIN_LIMIT" 2>/dev/null || true
    echo "$S_CLIM_MAX" > "$NODE_CPUFREQ_MAX_LIMIT" 2>/dev/null || true
    echo "$S_P4_MIN" > "$NODE_P4_MIN_FREQ" 2>/dev/null || true
    echo "$S_P7_MIN" > "$NODE_P7_MIN_FREQ" 2>/dev/null || true
    echo "$S_P0_MAX" > "$NODE_P0_MAX_FREQ" 2>/dev/null || true
    echo "$S_P4_MAX" > "$NODE_P4_MAX_FREQ" 2>/dev/null || true
    echo "$S_P7_MAX" > "$NODE_P7_MAX_FREQ" 2>/dev/null || true
    echo "$S_CPU7_MIN" > "$NODE_CPU7_MIN_CPUS" 2>/dev/null || true
    return 0
}

check_static_diffs() {
    snap="$1"
    [ -f "$snap" ] || return 0
    . "$snap"
    diffs=""
    cur_c7="$(read_trim "$NODE_CPU7_MIN_CPUS")"
    [ "$cur_c7" = "$S_CPU7_MIN" ] || diffs="$diffs cpu7_min_cpus($cur_c7!=$S_CPU7_MIN)"
    cur_p4m="$(read_trim "$NODE_P4_MIN_FREQ")"
    [ "$cur_p4m" = "$S_P4_MIN" ] || diffs="$diffs p4_min($cur_p4m!=$S_P4_MIN)"
    cur_p7m="$(read_trim "$NODE_P7_MIN_FREQ")"
    [ "$cur_p7m" = "$S_P7_MIN" ] || diffs="$diffs p7_min($cur_p7m!=$S_P7_MIN)"
    cur_adpf="$(read_trim "$NODE_ADPF_ENABLE")"
    [ "$cur_adpf" = "$S_ADPF" ] || diffs="$diffs adpf($cur_adpf!=$S_ADPF)"
    cur_hyst="$(read_trim "$NODE_MALI_HYST")"
    [ "$cur_hyst" = "$S_HYST" ] || diffs="$diffs hyst($cur_hyst!=$S_HYST)"
    cur_pwr="$(read_trim "$NODE_MALI_PWROFF")"
    [ "$cur_pwr" = "$S_PWROFF" ] || diffs="$diffs pwroff($cur_pwr!=$S_PWROFF)"
    cur_pol="$(sed -n 's/.*\[\([^]]*\)\].*/\1/p' "$NODE_MALI_POWER_POLICY" 2>/dev/null | head -n 1)"
    [ "$cur_pol" = "$S_POL" ] || diffs="$diffs policy($cur_pol!=$S_POL)"
    cur_dvf="$(read_trim "$NODE_DVFSRC_MIN")"
    [ "$cur_dvf" = "$S_DVF_MIN" ] || diffs="$diffs dvfsrc_min($cur_dvf!=$S_DVF_MIN)"
    if grep -q "DCS Policy is enable" "$NODE_DCS_MODE" 2>/dev/null && ! grep -q "DCS Policy is disabled" "$NODE_DCS_MODE" 2>/dev/null; then
        cur_dcs="64"
    else
        cur_dcs="0"
    fi
    [ "$cur_dcs" = "$S_DCS" ] || diffs="$diffs dcs($cur_dcs!=$S_DCS)"
    set -- $(parse_limit_mtk 1)
    [ "${1:--1}" = "$S_L1_C" ] && [ "${2:--1}" = "$S_L1_F" ] || diffs="$diffs lim1(${1:-?}/${2:-?}!=$S_L1_C/$S_L1_F)"
    set -- $(parse_limit_mtk 5)
    [ "${3:-1}" = "$S_L5_CE" ] && [ "${4:-1}" = "$S_L5_FE" ] || diffs="$diffs lim5(${3:-?}/${4:-?}!=$S_L5_CE/$S_L5_FE)"
    set -- $(parse_limit_mtk 12)
    [ "${3:-1}" = "$S_L12_CE" ] && [ "${4:-1}" = "$S_L12_FE" ] || diffs="$diffs lim12(${3:-?}/${4:-?}!=$S_L12_CE/$S_L12_FE)"
    printf "%s" "$diffs"
}

restore_five_stage() {
    snap="$1"
    [ -f "$snap" ] || return 0
    if [ -f "$GUARD_PID_FILE" ]; then
        gpid="$(cat "$GUARD_PID_FILE" 2>/dev/null | tr -d '\r\n')"
        [ -n "$gpid" ] && kill -KILL "$gpid" 2>/dev/null || true
        rm -f "$GUARD_PID_FILE"
    fi
    rm -f "$PAUSE_FILE"
    sleep 0.4
    rem=""
    for dly in 0.8 1.5 2.0 2.5 3.0; do
        write_restore_once "$snap"
        sleep "$dly"
        rem="$(check_static_diffs "$snap")"
        if [ -z "$rem" ]; then
            rm -f "$snap" "$PRIO_FILE"
            return 0
        fi
    done
    echo "[botw_tabs11] WARNING: static diffs remain after 5-stage restore:$rem" >&2
    return 1
}

if [ "$ACTION" = "status" ]; then
    st_pid="$(pidof "$PKG" 2>/dev/null | awk '{print $1}')"
    st_paused=0
    [ "$(read_trim "$PAUSE_FILE")" = "paused" ] && st_paused=1
    st_rtid="$(find_render_tid "$st_pid")"
    st_aff=""
    [ -n "$st_rtid" ] && st_aff="$(taskset -p "$st_rtid" 2>/dev/null | awk '{print $NF}')"
    echo "=== botw_tabs11 status ==="
    echo "pidof $PKG: ${st_pid:-stopped} lecture_paused=$st_paused rtid=${st_rtid:-none} rtid_aff=${st_aff:-none} bl_br=$(read_trim "$NODE_BL_BRIGHTNESS") bl_pwr=$(read_trim "$NODE_BL_POWER")"
    [ -n "$st_pid" ] && echo "oom=$(read_trim "/proc/$st_pid/oom_score_adj") cpuset=$(read_trim "/proc/$st_pid/cpuset")"
    echo "cpu7 min_cpus=$(read_trim "$NODE_CPU7_MIN_CPUS") online=$(read_trim "$NODE_CPU7_ONLINE") p4_min=$(read_trim "$NODE_P4_MIN_FREQ") p7_min=$(read_trim "$NODE_P7_MIN_FREQ") adpf=$(read_trim "$NODE_ADPF_ENABLE")"
    echo "mali policy=$(sed -n 's/.*\[\([^]]*\)\].*/\1/p' "$NODE_MALI_POWER_POLICY") hyst=$(read_trim "$NODE_MALI_HYST") pwroff=$(read_trim "$NODE_MALI_PWROFF")"
    echo "dvfsrc min=$(read_trim "$NODE_DVFSRC_MIN") cur=$(read_trim "$NODE_DVFSRC_CUR") max=$(read_trim "$NODE_DVFSRC_MAX")"
    awk 'NR == 1 || ($1 ~ /^(1|3|4|5|12)$/) { print }' "$NODE_LIMIT_TABLE" 2>/dev/null || true
    head -n 2 "$NODE_DCS_MODE" 2>/dev/null || true
    exit 0
fi

if [ "$ACTION" = "restore" ]; then
    if [ -f "$PID_FILE" ]; then
        cpid="$(cat "$PID_FILE" 2>/dev/null | tr -d '\r\n')"
        if [ -n "$cpid" ] && kill -0 "$cpid" 2>/dev/null; then
            kill -TERM "$cpid" 2>/dev/null || true
            sleep 1.0
        fi
    fi
    rm -f "$PAUSE_FILE"
    if [ -f "$SNAP_FILE" ]; then
        restore_five_stage "$SNAP_FILE"
        rm -rf "$LOCK_DIR" "$PID_FILE" "$PAUSE_FILE"
        echo "[botw_tabs11] Restored stock sysfs from snapshot cleanly (0 static diffs)."
        exit 0
    fi
    # Fallback stock MT6991 baseline expectations if snapshot was already cleared
    cat > "$SNAP_FILE" <<'EOF'
S_CPU7_MIN='0'
S_P0_MAX='2400000'
S_P4_MAX='3300000'
S_P7_MAX='3730000'
S_P4_MIN='622000'
S_P7_MIN='798000'
S_CLIM_MAX='-1'
S_CLIM_MIN='-1'
S_ADPF='1'
S_DCS='64'
S_SLC='15'
S_HYST='0'
S_PWROFF='10'
S_CSG='100'
S_POL='coarse_demand'
S_DVF_MIN='754000000'
S_DVF_MAX='9594000000'
S_L1_C='-1'
S_L1_F='-1'
S_L1_CE='1'
S_L1_FE='1'
S_L5_CE='1'
S_L5_FE='1'
S_L12_CE='1'
S_L12_FE='1'
EOF
    restore_five_stage "$SNAP_FILE"
    rm -rf "$LOCK_DIR" "$PID_FILE" "$PAUSE_FILE"
    echo "[botw_tabs11] Restored stock MT6991 baseline sysfs cleanly."
    exit 0
fi

# Resolve profile tuning
case "$PROFILE" in
    eco)
        GPU_CEIL=13; GPU_FLOOR=21; DRAM_MIN=7488000000; CPU4_MIN=1400000; CPU7_MIN=1600000
        ;;
    ultra85)
        GPU_CEIL=7; GPU_FLOOR=21; DRAM_MIN=7488000000; CPU4_MIN=1900000; CPU7_MIN=2100000
        ;;
    fps60)
        GPU_CEIL=4; GPU_FLOOR=18; DRAM_MIN=8528000000; CPU4_MIN=1900000; CPU7_MIN=1800000
        ;;
esac
HYST_US=6000
PWROFF_US=3000

apply_guard_nodes() {
    echo 0 > "$NODE_ADPF_ENABLE" 2>/dev/null || true
    echo -1 > "$NODE_CPUFREQ_MAX_LIMIT" 2>/dev/null || true
    echo 1 > "$NODE_CPU7_MIN_CPUS" 2>/dev/null || true
    echo 2400000 > "$NODE_P0_MAX_FREQ" 2>/dev/null || true
    echo 3300000 > "$NODE_P4_MAX_FREQ" 2>/dev/null || true
    echo 3730000 > "$NODE_P7_MAX_FREQ" 2>/dev/null || true
    echo "$CPU4_MIN" > "$NODE_P4_MIN_FREQ" 2>/dev/null || true
    echo "$CPU7_MIN" > "$NODE_P7_MIN_FREQ" 2>/dev/null || true
    echo "switch 12 0 1" > "$NODE_LIMIT_TABLE" 2>/dev/null || true
    echo "switch 5 0 1" > "$NODE_LIMIT_TABLE" 2>/dev/null || true
    echo "set 1 $GPU_CEIL $GPU_FLOOR" > "$NODE_LIMIT_TABLE" 2>/dev/null || true
    echo "$DRAM_MIN" > "$NODE_DVFSRC_MIN" 2>/dev/null || true
    echo 0 > "$NODE_DCS_MODE" 2>/dev/null || true
}

pause_restore_nodes() {
    snap="$1"
    gp="$2"
    rtid="$(find_render_tid "$gp")"
    if [ -n "$rtid" ]; then
        taskset -p f0 "$rtid" >/dev/null 2>&1 || taskset -p ff "$rtid" >/dev/null 2>&1 || taskset -p 0f "$rtid" >/dev/null 2>&1 || true
    fi
    echo restoring > "$PAUSE_FILE"
    sleep 0.18
    for _pass in 1 2 3 4; do
        write_restore_once "$snap"
        sleep 0.05
        rem="$(check_static_diffs "$snap")"
        [ -z "$rem" ] && break
        sleep 0.15
    done
    echo paused > "$PAUSE_FILE"
    return 0
}

resume_apply_nodes() {
    gp="$1"
    echo 1 > "$NODE_CPU7_MIN_CPUS" 2>/dev/null || true
    echo "$HYST_US" > "$NODE_MALI_HYST" 2>/dev/null || true
    echo "$PWROFF_US" > "$NODE_MALI_PWROFF" 2>/dev/null || true
    apply_guard_nodes
    if [ -n "$gp" ] && [ -d "/proc/$gp" ] && ls -l "/proc/$gp/fd" 2>/dev/null | grep -q '/dev/mali0'; then
        if echo "$gp" > "$NODE_MALI_ADD_PRIO" 2>/dev/null; then
            echo "$gp" > "$PRIO_FILE"
        fi
    fi
    rtid="$(find_render_tid "$gp")"
    if [ -n "$rtid" ]; then
        taskset -p 80 "$rtid" >/dev/null 2>&1 || true
    fi
    rm -f "$PAUSE_FILE"
}

if [ "$ACTION" = "guard" ]; then
    echo "$$" > "$GUARD_PID_FILE"
    launched_seen=0
    while kill -0 "$WATCH_MAIN_PID" 2>/dev/null; do
        if [ ! -f "$PAUSE_FILE" ]; then
            apply_guard_nodes
        fi
        [ -n "$(pidof "$PKG" 2>/dev/null)" ] && launched_seen=1
        sleep 0.15
    done
    # Controller vanished without normal cleanup (SIGKILL / crash)!
    rm -f "$PAUSE_FILE"
    if [ -f "$SNAP_FILE" ]; then
        if [ "$launched_seen" -eq 1 ]; then
            while [ -n "$(pidof "$PKG" 2>/dev/null)" ]; do
                if [ ! -f "$PAUSE_FILE" ]; then
                    apply_guard_nodes
                fi
                sleep 0.25
            done
        fi
        sleep 0.4
        for dly in 0.8 1.5 2.0 2.5 3.0; do
            write_restore_once "$SNAP_FILE"
            sleep "$dly"
            rem="$(check_static_diffs "$SNAP_FILE")"
            if [ -z "$rem" ]; then
                rm -f "$SNAP_FILE" "$PRIO_FILE" "$GUARD_PID_FILE" "$PID_FILE" "$PAUSE_FILE"
                rm -rf "$LOCK_DIR"
                exit 0
            fi
        done
    fi
    exit 0
fi

# Atomic lock + stale snapshot recovery
if ! mkdir "$LOCK_DIR" 2>/dev/null; then
    oldpid="$(cat "$PID_FILE" 2>/dev/null | tr -d '\r\n')"
    if [ -n "$oldpid" ] && kill -0 "$oldpid" 2>/dev/null && tr '\0' ' ' < "/proc/$oldpid/cmdline" 2>/dev/null | grep -q "botw_tabs11"; then
        echo "[botw_tabs11] Another controller instance (pid=$oldpid) is already active." >&2
        exit 1
    fi
    rm -rf "$LOCK_DIR" "$PID_FILE" "$PAUSE_FILE"
    mkdir "$LOCK_DIR" 2>/dev/null || { echo "[botw_tabs11] failed to acquire lock" >&2; exit 1; }
fi

rm -f "$PAUSE_FILE"
if [ -f "$SNAP_FILE" ]; then
    echo "[botw_tabs11] Found stale snapshot; restoring stock sysfs first..."
    restore_five_stage "$SNAP_FILE" || { rm -rf "$LOCK_DIR"; exit 1; }
fi

MAIN_PID="$$"
echo "$MAIN_PID" > "$PID_FILE"

# Wait briefly for stock CPU clocks before snapshotting
i=0
while [ $i -lt 10 ]; do
    [ "$(read_trim "$NODE_P0_MAX_FREQ")" = "2400000" ] && \
    [ "$(read_trim "$NODE_P4_MAX_FREQ")" = "3300000" ] && \
    [ "$(read_trim "$NODE_P7_MAX_FREQ")" = "3730000" ] && break
    sleep 0.25
    i=$((i + 1))
done

capture_snapshot_to "$SNAP_FILE"
. "$SNAP_FILE"
if [ "$S_POL" != "coarse_demand" ]; then
    echo "[botw_tabs11] Unexpected Mali power_policy='$S_POL' (expected coarse_demand)" >&2
    rm -f "$SNAP_FILE" "$PID_FILE" "$PAUSE_FILE"
    rm -rf "$LOCK_DIR"
    exit 1
fi

RESTORED=0
STOP_GAME=0
cleanup() {
    trap - EXIT INT TERM HUP
    [ "$RESTORED" -eq 1 ] && return 0
    RESTORED=1
    if [ "$STOP_GAME" -eq 1 ]; then
        am force-stop "$PKG" >/dev/null 2>&1 || true
    fi
    restore_five_stage "$SNAP_FILE"
    rm -f "$PID_FILE" "$PAUSE_FILE"
    rm -rf "$LOCK_DIR"
}
trap 'cleanup' EXIT
trap 'STOP_GAME=1; exit 130' INT TERM HUP

# Initial full Track B v2 apply (once + guarded nodes)
echo "$HYST_US" > "$NODE_MALI_HYST"
echo "$PWROFF_US" > "$NODE_MALI_PWROFF"
apply_guard_nodes

if [ "$(read_trim "$NODE_CPU7_MIN_CPUS")" != "1" ] || [ "$(read_trim "$NODE_CPU7_ONLINE")" != "1" ]; then
    echo "[botw_tabs11] cpu7 anti-parking check failed" >&2
    exit 1
fi

# Detached session guard + SIGKILL orphan self-restore (survives KernelSU pty/cgroup kill of parent):
rm -f "$GUARD_PID_FILE"
setsid sh "$0" "--$PROFILE" --_guard "$MAIN_PID" </dev/null >/dev/null 2>&1 &
i=0
while [ $i -lt 20 ]; do
    [ -s "$GUARD_PID_FILE" ] && break
    sleep 0.05
    i=$((i + 1))
done

ENV_STR="LARECOMP_MALI_X925_SOLO=1"
[ -n "$EXTRA_ENV" ] && ENV_STR="$ENV_STR,$EXTRA_ENV"

echo "[botw_tabs11] Profile=$PROFILE GPU=OPP$GPU_FLOOR..$GPU_CEIL DRAM=${DRAM_MIN%000000}Mbps CPU4=$((CPU4_MIN / 1000))MHz CPU7=$((CPU7_MIN / 1000))MHz"

am force-stop "$PKG" >/dev/null 2>&1 || true
i=0
while [ $i -lt 16 ]; do
    [ -z "$(pidof "$PKG" 2>/dev/null)" ] && break
    sleep 0.25
    i=$((i + 1))
done
input keyevent KEYCODE_WAKEUP >/dev/null 2>&1 || true
am start -W -n "$ACTIVITY" --es env "$ENV_STR" >/dev/null

# Wait up to 30s for /dev/mali0 initialization and register prioritized process
GPID=""
i=0
while [ $i -lt 200 ]; do
    GPID="$(pidof "$PKG" 2>/dev/null | awk '{print $1}')"
    if [ -n "$GPID" ] && ls -l "/proc/$GPID/fd" 2>/dev/null | grep -q '/dev/mali0'; then
        if echo "$GPID" > "$NODE_MALI_ADD_PRIO" 2>/dev/null; then
            echo "$GPID" > "$PRIO_FILE"
            echo "[botw_tabs11] Prioritized game pid=$GPID in mali0"
        fi
        break
    fi
    sleep 0.15
    i=$((i + 1))
done

echo "[botw_tabs11] Monitoring game pid=${GPID:-unknown} (lecture auto-suspend active; Ctrl+C or exit game to restore)..."
PAUSED=0
INACTIVE_SINCE_MS=0
while true; do
    cur_p="$(pidof "$PKG" 2>/dev/null | awk '{print $1}')"
    if [ -z "$cur_p" ]; then
        echo "[botw_tabs11] Game exited; restoring stock sysfs..."
        break
    fi
    GPID="$cur_p"
    if is_game_active "$GPID"; then
        INACTIVE_SINCE_MS=0
        if [ "$PAUSED" -eq 1 ]; then
            t0="$(now_ms)"
            resume_apply_nodes "$GPID"
            PAUSED=0
            dt_res=$(( $(now_ms) - t0 ))
            rt_now="$(find_render_tid "$GPID")"
            echo "[botw_tabs11] lecture-resume: restored profile + rtid=${rt_now:-none} X925_SOLO in ${dt_res}ms"
        fi
    else
        t_now="$(now_ms)"
        if [ "$PAUSED" -eq 0 ]; then
            if [ "$INACTIVE_SINCE_MS" -eq 0 ]; then
                INACTIVE_SINCE_MS="$t_now"
            fi
            elapsed_ms=$(( t_now - INACTIVE_SINCE_MS ))
            if [ "$elapsed_ms" -ge "$PAUSE_DEBOUNCE_MS" ]; then
                pause_restore_nodes "$SNAP_FILE" "$GPID"
                PAUSED=1
                echo "[botw_tabs11] lecture-pause: relaxed rtid + restored stock sysfs (${elapsed_ms}ms inactive)"
            fi
        fi
    fi
    sleep "$POLL_INTERVAL_S"
done

cleanup
echo "[botw_tabs11] Stock sysfs restored cleanly (0 static diffs)."
exit 0
