%struct.RWByteAddressBuffer = type { i32 }
%dx.types.ResRet.i32 = type { i32, i32, i32, i32, i32 }
@counts = external addrspace(3) global [4 x i32], align 4
declare i32 @dx.op.groupId.i32(i32, i32)
declare i32 @dx.op.flattenedThreadIdInGroup.i32(i32)
declare %dx.types.Handle @dx.op.createHandleFromBinding(i32, %dx.types.ResBind, i32, i1)
declare %dx.types.Handle @dx.op.annotateHandle(i32, %dx.types.Handle, %dx.types.ResourceProperties)
declare %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32, %dx.types.Handle, i32, i32, i8, i32)
declare void @dx.op.rawBufferStore.i32(i32, %dx.types.Handle, i32, i32, i32, i32, i32, i32, i8, i32)
declare void @dx.op.barrier(i32, i32)
%dx.types.fouri32 = type { i32, i32, i32, i32 }
declare %dx.types.fouri32 @dx.op.waveActiveBallot(i32, i1)
declare i32 @dx.op.unaryBits.i32(i32, i32)
declare i1 @dx.op.waveIsFirstLane(i32)
; ENTRY
define void @main() {
  %globalG = call i32 @dx.op.groupId.i32(i32 94, i32 0)
  %emu.p = call i32 @dx.op.flattenedThreadIdInGroup.i32(i32 96)
  %u0 = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind { i32 0, i32 0, i32 999, i8 1 }, i32 0, i1 false)
  %uav = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %u0, %dx.types.ResourceProperties { i32 4107, i32 0 })
  %byteG = shl i32 %globalG, 2
; ENTRY
  %mapAddr = add i32 %byteG, 4202560
  %mapValue = call %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32 139, %dx.types.Handle %uav, i32 %mapAddr, i32 undef, i8 1, i32 4)
  %emu.gx = extractvalue %dx.types.ResRet.i32 %mapValue, 0
; ENTRY
  %base = shl i32 %globalG, 7
  %slot = add i32 %base, %emu.p
  %dest = shl i32 %slot, 4
  %ballot = call %dx.types.fouri32 @dx.op.waveActiveBallot(i32 116, i1 %emu.live)
  %votes = extractvalue %dx.types.fouri32 %ballot, 0
  %leader = call i1 @dx.op.waveIsFirstLane(i32 110)
  br i1 %leader, label %publish, label %join
publish:
  %warp = lshr i32 %emu.p, 5
  %ptr = getelementptr [4 x i32], [4 x i32] addrspace(3)* @counts, i32 0, i32 %warp
  store i32 %votes, i32 addrspace(3)* %ptr, align 4
  br label %join
join:
  call void @dx.op.barrier(i32 80, i32 9)
  br i1 %emu.live, label %emit, label %check
emit:
  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle %uav, i32 %dest, i32 undef, i32 %emu.i0, i32 %emu.i1, i32 %emu.i2, i32 undef, i8 7, i32 4)
  br label %check
check:
  %first = icmp eq i32 %emu.p, 0
  br i1 %first, label %sum, label %done
sum:
  %ptr0 = getelementptr [4 x i32], [4 x i32] addrspace(3)* @counts, i32 0, i32 0
  %n0 = load i32, i32 addrspace(3)* %ptr0, align 4
  %ptr1 = getelementptr [4 x i32], [4 x i32] addrspace(3)* @counts, i32 0, i32 1
  %n1 = load i32, i32 addrspace(3)* %ptr1, align 4
  %ptr2 = getelementptr [4 x i32], [4 x i32] addrspace(3)* @counts, i32 0, i32 2
  %n2 = load i32, i32 addrspace(3)* %ptr2, align 4
  %ptr3 = getelementptr [4 x i32], [4 x i32] addrspace(3)* @counts, i32 0, i32 3
  %n3 = load i32, i32 addrspace(3)* %ptr3, align 4
  %maskOff = shl i32 %globalG, 4
  %maskPtr = add i32 %maskOff, 4210752
  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle %uav, i32 %maskPtr, i32 undef, i32 %n0, i32 %n1, i32 %n2, i32 %n3, i8 15, i32 4)
  %c0 = call i32 @dx.op.unaryBits.i32(i32 31, i32 %n0)
  %c1 = call i32 @dx.op.unaryBits.i32(i32 31, i32 %n1)
  %c2 = call i32 @dx.op.unaryBits.i32(i32 31, i32 %n2)
  %c3 = call i32 @dx.op.unaryBits.i32(i32 31, i32 %n3)
  %lo = add i32 %c0, %c1
  %hi = add i32 %c2, %c3
  %active = add i32 %lo, %hi
  %total = mul i32 %active, 3
  %target = add i32 %byteG, 4194304
  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle %uav, i32 %target, i32 undef, i32 %total, i32 undef, i32 undef, i32 undef, i8 1, i32 4)
  br label %done
done:
  ret void
}
