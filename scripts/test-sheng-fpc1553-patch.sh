#!/usr/bin/env bash
# 只读检查指定内核工作区。写入与反向验证均限于临时归档。
set -euo pipefail
export GIT_NO_LAZY_FETCH=1 GIT_OPTIONAL_LOCKS=0
kernel=${1:?用法：test-sheng-fpc1553-patch.sh 内核仓库}
patch=$(realpath "$(dirname "$0")/../docs/patches/fpc1553-wake-cleanup-draft.patch")
rev=125eb0c0bfb52e1ce3e15c1b8c976031fba09501
dts=arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dts
misc=drivers/input/misc
git -C "$kernel" apply --check --whitespace=error-all "$patch"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
git -C "$kernel" archive "$rev" "$dts" "$misc" | tar -x -C "$tmp"
cd "$tmp"
git apply --check --whitespace=error-all "$patch"
git apply --whitespace=error-all "$patch"
# 三个未改变的候选 blob 可以脱离 PR #5 归档独立复核。
[[ $(git hash-object "$dts") == 1658285555daac865b98b13d596d6ab68a1f06ca ]]
[[ $(git hash-object "$misc/Kconfig") == 3c1193ac799b5f467042f5339711e8bd376ec116 ]]
[[ $(git hash-object "$misc/Makefile") == f2085040c8c6650ca5c463a39578ceb8f71e3df1 ]]
git apply --check -R "$patch"
# 直接运行补丁中的 sysfs、IRQ 和电源处理函数。桩只模拟单线程返回值与引用计数。
cat > abi.c <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
struct device { void *data; bool wake; int kobj; };
struct device_attribute {};
struct mutex { int locked; };
typedef int atomic_t;
typedef long long atomic64_t;
typedef int irqreturn_t;
static int irq_on, pulses, gpio, power, fail_off, fail_wake;
#define IRQ_HANDLED 1
#define FPC1552_WAKEUP_MS 2000
#define dev_get_drvdata(d) ((d)->data)
#define atomic_set(p,v) (*(p)=(v))
#define atomic64_inc(p) (++*(p))
#define atomic64_read(p) (*(p))
#define atomic_xchg(p,v) __atomic_exchange_n(p,v,__ATOMIC_SEQ_CST)
#define device_may_wakeup(d) ((d)->wake)
#define device_set_wakeup_enable(d,v) (fail_wake ? -ENOMEM : ((d)->wake=(v),0))
#define pm_wakeup_event(d,n) (++pulses)
#define sysfs_notify(...) ((void)0)
#define sysfs_emit sprintf
#define sysfs_streq(a,b) (!strcmp(a,b))
#define kstrtobool(a,b) (-EINVAL)
#define regulator_enable(d) (++power,0)
#define regulator_disable(d) (fail_off ? -EBUSY : (--power,0))
#define gpiod_set_value_cansleep(d,v) 0
#define gpiod_get_value_cansleep(d) gpio
#define usleep_range(...) ((void)0)
#define dev_err(...) ((void)0)
#define mutex_lock(p) assert((p)->locked++ == 0)
#define mutex_unlock(p) assert(--(p)->locked == 0)
#define lockdep_assert_held(p) assert((p)->locked == 1)
static void unlock(struct mutex **p) { mutex_unlock(*p); }
#define guard(x) GUARD
#define GUARD(p) struct mutex *guardp __attribute__((cleanup(unlock)))=p; mutex_lock(p)
#define enable_irq(n) assert(++irq_on==1)
#define disable_irq(n) assert(--irq_on==0)
C
sed -n '/^struct fpc1552_data {/,/^static struct attribute /p' "$misc/fpc1552.c" |
    sed '/^static DEVICE_ATTR/d; /^static struct attribute /d' >> abi.c
cat >> abi.c <<'C'
int main(void) {
    struct fpc1552_data f={};
    struct device d={.data=&f}; f.dev=&d;
    char buf[64]={};
    assert(fingerdown_wait_store(&d,NULL,"enable",6)==-EHOSTDOWN);
    assert(device_prepare_store(&d,NULL,"enable",6)==6 && power==1 && irq_on==1);
    assert(fingerdown_wait_store(&d,NULL,"enable",6)==6);
    assert(fingerdown_wait_store(&d,NULL,"bad",3)==-EINVAL);
    assert(fpc1552_irq_thread(1,&f)==1 && !pulses);
    assert(irq_store(&d,NULL,"ack",3)==3 && irq_store(&d,NULL,"bad",3)==-EINVAL);
    assert(irq_show(&d,NULL,buf)==2 && !strcmp(buf,"1\n"));
    assert(irq_show(&d,NULL,buf)==2 && !strcmp(buf,"0\n"));
    fail_wake=1;
    assert(wakeup_enable_store(&d,NULL,"enable",6)==-ENOMEM && !d.wake);
    fail_wake=0;
    assert(wakeup_enable_store(&d,NULL,"enable",6)==6 && d.wake);
    fpc1552_irq_thread(1,&f); fpc1552_irq_thread(1,&f);
    assert(pulses==2 && f.irq_count==3 && f.irq_pending);
    gpio=-EIO;
    assert(irq_show(&d,NULL,buf)==-EIO && f.irq_pending);
    gpio=0;
    assert(hw_reset_store(&d,NULL,"reset",5)==5 && !f.irq_pending && irq_on && power==1);
    d.wake=false;
    assert(wakeup_enable_show(&d,NULL,buf)==2 && !strcmp(buf,"0\n"));
    fail_off=1;
    assert(device_prepare_store(&d,NULL,"disable",7)==-EBUSY && !f.prepared && !irq_on && f.powered);
    fail_off=0;
    assert(device_prepare_store(&d,NULL,"disable",7)==7 && !power);
    gpio=-EIO;
    assert(device_prepare_store(&d,NULL,"enable",6)==-EIO && !f.prepared && !power && !irq_on);
    puts("FPC ABI and power mock passed");
}
C
cc -std=gnu11 -O2 abi.c -o abi
./abi
echo 'sheng FPC patch checks passed'
