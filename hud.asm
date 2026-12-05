	mflr r12
	bl 0x82abdf08
	stfd f31,-80(r1)
	stwu r1,-192(r1)
	mr r28,r3
	bl 0x823f6190
	mr r3,r28
	bl 0x823f6710
	lis r26,-32034
	lwz r11,16188(r26)
	cmplwi cr6,r11,0
	beq cr6,0x823f5544
	rotlwi r10,r11,0
	lwz r11,292(r10)
	cmplwi cr6,r11,0
	beq cr6,0x823f5544
	addi r11,r11,-32
	cmplwi cr6,r11,0
	bne cr6,0x823f554c
loc_823F5544:
	li r24,0
	b 0x823f55a8
loc_823F554C:
	lwz r11,292(r10)
	li r24,0
	cmplwi cr6,r11,0
	addi r11,r11,-32
	bne cr6,0x823f5564
	mr r11,r24
loc_823F5564:
	lwz r3,5152(r11)
	cmplwi cr6,r3,0
	beq cr6,0x823f55a8
	lwz r11,0(r3)
	lwz r11,20(r11)
	mtctr r11
	bctrl
	cmplwi cr6,r3,0
	beq cr6,0x823f55a8
	lwz r11,0(r3)
	mr r27,r3
	lwz r11,196(r11)
	mtctr r11
	bctrl
	clrlwi r11,r3,24
	cmplwi cr6,r11,0
	bne cr6,0x823f55ac
loc_823F55A8:
	mr r27,r24
loc_823F55AC:
	lwz r11,16188(r26)
	mr r25,r24
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	rotlwi r10,r11,0
	lwz r11,292(r10)
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	addi r11,r11,-32
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	lwz r11,292(r10)
	cmplwi cr6,r11,0
	addi r11,r11,-32
	bne cr6,0x823f55ec
	mr r11,r24
loc_823F55EC:
	lwz r11,5152(r11)
	cmpwi cr6,r11,0
	beq cr6,0x823f58a0
	lwz r11,292(r10)
	cmplwi cr6,r11,0
	addi r11,r11,-32
	bne cr6,0x823f560c
	mr r11,r24
loc_823F560C:
	lwz r3,5152(r11)
	lwz r11,0(r3)
	lwz r11,32(r11)
	mtctr r11
	bctrl
	mr r31,r3
	cmplwi cr6,r31,0
	beq cr6,0x823f58a0
	addi r4,r31,32
	lwz r11,16188(r26)
	addi r3,r1,96
	addi r30,r11,32
	lwz r11,0(r4)
	lwz r11,12(r11)
	mtctr r11
	bctrl
	lwz r11,0(r30)
	mr r29,r3
	mr r4,r30
	addi r3,r1,80
	lwz r11,12(r11)
	mtctr r11
	bctrl
	mr r11,r3
	lvx128 v0,r0,r29
	lwz r10,0(r31)
	mr r3,r31
	lvx128 v13,r0,r11
	addi r11,r1,96
	vsubfp v0,v13,v0
	lwz r10,336(r10)
	stvx v0,r0,r11
	mtctr r10
	bctrl
	lis r10,-32027
	lfs f0,96(r1)
	addi r11,r1,80
	stfs f0,80(r1)
	addi r30,r31,52
	lfs f0,100(r1)
	stfs f0,84(r1)
	lwz r4,9200(r10)
	lis r10,-32249
	lfs f0,104(r1)
	stfs f0,88(r1)
	lfs f0,8908(r10)
	addi r10,r3,32
	stfs f0,92(r1)
	addi r9,r1,80
	stfs f0,108(r1)
	mr r3,r30
	lvx128 v0,r0,r9
	ld r9,0(r10)
	ld r10,8(r10)
	std r9,0(r11)
	std r10,8(r11)
	lfs f0,80(r1)
	stfs f0,96(r1)
	lfs f0,84(r1)
	stfs f0,100(r1)
	lfs f0,88(r1)
	stfs f0,104(r1)
	addi r11,r1,96
	lvx128 v13,r0,r11
	addi r11,r1,96
	vmsum3fp128 v0,v13,v0
	stvx v0,r0,r11
	lfs f0,96(r1)
	stfs f0,252(r28)
	lwz r11,0(r30)
	lwz r11,4(r11)
	mtctr r11
	bctrl
	clrlwi r11,r3,24
	cmplwi cr6,r11,0
	beq cr6,0x823f5794
	lwz r11,5148(r31)
	cmplwi cr6,r11,0
	beq cr6,0x823f5794
	addi r11,r11,-32
	cmplwi cr6,r11,0
	beq cr6,0x823f5794
	lwz r11,0(r31)
	mr r3,r31
	lwz r11,196(r11)
	mtctr r11
	bctrl
	clrlwi r11,r3,24
	cmplwi cr6,r11,0
	beq cr6,0x823f5794
	lwz r11,5148(r31)
	cmplwi cr6,r11,0
	addi r3,r11,-32
	bne cr6,0x823f5788
	mr r3,r24
loc_823F5788:
	lwz r4,16188(r26)
	bl 0x822b7570
	mr r25,r3
loc_823F5794:
	lis r11,-31990
	lwz r10,0(r30)
	mr r3,r30
	lwz r4,-7656(r11)
	lwz r11,4(r10)
	mtctr r11
	bctrl
	clrlwi r11,r3,24
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	lwz r10,3136(r31)
	lwz r11,188(r10)
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	addi r11,r11,-32
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	lwz r11,188(r10)
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	addi r11,r11,-32
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	lwz r11,188(r10)
	cmplwi cr6,r11,0
	addi r11,r11,-32
	bne cr6,0x823f5804
	mr r11,r24
loc_823F5804:
	addi r3,r11,52
	lis r11,-32027
	lwz r4,9516(r11)
	lwz r11,0(r3)
	lwz r11,4(r11)
	mtctr r11
	bctrl
	clrlwi r11,r3,24
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	lwz r11,3136(r31)
	lwz r11,188(r11)
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	addi r31,r11,-32
	cmplwi cr6,r31,0
	beq cr6,0x823f58a0
	lwz r11,292(r31)
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	addi r11,r11,-32
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	lwz r11,292(r31)
	cmplwi cr6,r11,0
	addi r3,r11,-32
	bne cr6,0x823f5874
	mr r3,r24
loc_823F5874:
	lwz r11,0(r3)
	lwz r11,196(r11)
	mtctr r11
	bctrl
	clrlwi r11,r3,24
	cmplwi cr6,r11,0
	beq cr6,0x823f58a0
	mr r3,r31
	lwz r4,16188(r26)
	bl 0x822b7570
	mr r25,r3
loc_823F58A0:
	li r31,1
	cmplwi cr6,r27,0
	beq cr6,0x823f5918
	lwz r11,168(r28)
	cmplwi cr6,r11,0
	beq cr6,0x823f5918
	lwz r11,292(r11)
	cmplwi cr6,r11,0
	addi r11,r11,-32
	bne cr6,0x823f58cc
	mr r11,r24
loc_823F58CC:
	cmplw cr6,r27,r11
	bne cr6,0x823f5918
	mr r27,r24
	stb r31,172(r28)
loc_823F58DC:
	cmplwi cr6,r27,0
	stb r24,180(r28)
	beq cr6,0x823f5958
	lis r11,-31990
	addi r3,r27,52
	lwz r4,30528(r11)
	lwz r11,0(r3)
	lwz r11,4(r11)
	mtctr r11
	bctrl
	clrlwi r11,r3,24
	cmplwi cr6,r11,0
	beq cr6,0x823f5958
	stb r31,181(r28)
	b 0x823f595c
loc_823F5918:
	cmplwi cr6,r27,0
	stb r24,172(r28)
	beq cr6,0x823f58dc
	lwz r11,176(r28)
	cmplwi cr6,r11,0
	beq cr6,0x823f58dc
	lwz r11,292(r11)
	cmplwi cr6,r11,0
	addi r11,r11,-32
	bne cr6,0x823f5944
	mr r11,r24
loc_823F5944:
	cmplw cr6,r27,r11
	bne cr6,0x823f58dc
	li r11,1
	mr r27,r24
	stb r11,180(r28)
loc_823F5958:
	stb r24,181(r28)
loc_823F595C:
	lwz r11,56(r28)
	cmplw cr6,r27,r11
	bne cr6,0x823f5978
	lbz r11,80(r28)
	clrlwi r10,r25,24
	cmplw cr6,r10,r11
	beq cr6,0x823f5994
loc_823F5978:
	addi r3,r28,60
	stb r25,80(r28)
	stw r27,56(r28)
	lwz r11,0(r3)
	lwz r11,4(r11)
	mtctr r11
	bctrl
loc_823F5994:
	lwz r11,16188(r26)
	cmplwi cr6,r11,0
	beq cr6,0x823f5a00
	lwz r11,292(r11)
	cmplwi cr6,r11,0
	addi r11,r11,-32
	bne cr6,0x823f59b4
	mr r11,r24
loc_823F59B4:
	lwz r31,5152(r11)
	cmplwi cr6,r31,0
	beq cr6,0x823f5a00
	bl 0x8254c568
	lwz r11,0(r31)
	fmr f31,f1
	mr r3,r31
	lwz r11,64(r11)
	mtctr r11
	bctrl
	lwz r11,0(r31)
	mr r30,r3
	mr r3,r31
	lwz r11,32(r11)
	mtctr r11
	bctrl
	mr r4,r30
	fmr f1,f31
	bl 0x8259e390
loc_823F5A00:
	addi r1,r1,192
	lfd f31,-80(r1)
	b 0x82abdf58
