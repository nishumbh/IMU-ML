package com.kneepod.protocol

import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertNull
import org.junit.jupiter.api.Test

class KneeRangeTest {
    @Test
    fun neverNegativeAndImplausibleIsNull() {
        assertEquals(0.0, KneeRange.shown(-4.0))
        assertEquals(0.0, KneeRange.shown(-10.0))
        assertEquals(42.5, KneeRange.shown(42.5))
        assertEquals(160.0, KneeRange.shown(160.0))
        assertNull(KneeRange.shown(-10.1))
        assertNull(KneeRange.shown(175.0))
        assertNull(KneeRange.shown(null))
    }
}
