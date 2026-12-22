/* Jump table, hooked into the kernel by the build script (order = `spr` indices in mkkernel.py) */
	.globl _start
_start:	b cons
	b pb_irq
	b pb_enable_irq
	b pb_disable_irq
	b tick
	.globl debug_limit
debug_limit: .long 0	/* set by mkkernel.py --debug */
	b pmu_start	/* +24 */
	b pmu_time
	b pmu_set_time
	b pmu_power_off
	b pmu_restart
	b early	/* +44 */
	b mark_s	/* +48 */
cons:	/* in place of "mflr r0" of .scc_out_hw_dependent; r3 = character */
	mflr 0
	stwu 1,-64(1)
	stw 0,60(1); stw 2,56(1); stw 3,52(1)
	bl pbcons
	lwz 0,60(1); lwz 2,56(1); lwz 3,52(1)
	mtlr 0
	addi 1,1,64
	b CONS_RETURN
mark_s:	/* draw progress block r11, then continue at r12 (all arguments are preserved) */
	mflr 0
	stwu 1,-96(1)
	stw 0,88(1); stw 12,84(1); stw 3,16(1); stw 4,20(1); stw 5,24(1); stw 6,28(1); stw 7,32(1); stw 8,36(1); stw 9,40(1); stw 10,44(1)
	mr 3,11
	bl mark
	lwz 3,16(1); lwz 4,20(1); lwz 5,24(1); lwz 6,28(1); lwz 7,32(1); lwz 8,36(1); lwz 9,40(1); lwz 10,44(1)
	lwz 0,88(1); lwz 12,84(1)
	mtlr 0
	mtctr 12
	addi 1,1,96
	bctr
tick:	/* in place of "mflr r0" of .timer_interrupt: watchdogs, and with --debug enters the kernel debugger after a while */
	mflr 0
	stwu 1,-64(1)
	stw 0,60(1); stw 3,52(1); stw 4,48(1)
	bl pbdebug
	lwz 0,60(1); lwz 3,52(1); lwz 4,48(1)
	mtlr 0
	addi 1,1,64
	b TIMER_RETURN
	/* kcall2(fn,a,b): call a kernel function (PEF ABI: LR in 8(sp), parameter area from 24(sp)) from C */
	.globl kcall2
kcall2:	mflr 0
	stw 0,4(1)
	stwu 1,-96(1)
	mtctr 3
	mr 3,4
	mr 4,5
	bctrl
	addi 1,1,96
	lwz 0,4(1)
	mtlr 0
	blr
	/* kcall3(fn,a,b,c): the same with three arguments */
	.globl kcall3
kcall3:	mflr 0
	stw 0,4(1)
	stwu 1,-96(1)
	mtctr 3
	mr 3,4
	mr 4,5
	mr 5,6
	bctrl
	addi 1,1,96
	lwz 0,4(1)
	mtlr 0
	blr
	/* kn(fn,a..g): kernel function with up to seven arguments; ktime(): system_time in r3:r4 */
	.globl kn
kn:	mflr 0
	stw 0,4(1)
	stwu 1,-96(1)
	mtctr 3
	mr 3,4
	mr 4,5
	mr 5,6
	mr 6,7
	mr 7,8
	mr 8,9
	mr 9,10
	bctrl
	addi 1,1,96
	lwz 0,4(1)
	mtlr 0
	blr
	.globl ktime
ktime:	lis 3,K_system_time@h
	ori 3,3,K_system_time@l
	b kn
