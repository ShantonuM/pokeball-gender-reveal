package com.karemshantonu.genderreveal

import android.os.Bundle
import android.os.CountDownTimer
import android.view.View
import android.view.animation.OvershootInterpolator
import androidx.appcompat.app.AppCompatActivity
import com.karemshantonu.genderreveal.databinding.ActivityCardRevealBinding


/*******************************************************************************
 * CardRevealActivity
 *
 * Launched by MainActivity 40 seconds after the user confirms a gender.
 * Receives the gender char ('g' or 'b') via Intent extra EXTRA_GENDER.
 *
 * Flow:
 *   1. 3-2-1 countdown plays.
 *   2. Card scales in and stays on screen statically.
 *   3. No dismiss, no flip - card stays until back button is pressed.
 ******************************************************************************/
class CardRevealActivity : AppCompatActivity()
{
    /***************************************************************************
     * Data
     **************************************************************************/

    companion object
    {
        const val EXTRA_GENDER = "extra_gender"
    }

    private val COUNTDOWN_SECONDS = 3

    private lateinit var binding:       ActivityCardRevealBinding
    private var countdownTimer:         CountDownTimer? = null


    /***************************************************************************
     * Lifecycle
     **************************************************************************/

    override fun onCreate(savedInstanceState: Bundle?)
    {
        super.onCreate(savedInstanceState)

        binding = ActivityCardRevealBinding.inflate(layoutInflater)
        setContentView(binding.root)

        val gender = intent.getCharExtra(EXTRA_GENDER, 'g')
        val isGirl = gender == 'g'

        /* Set card drawable */
        binding.ivCard.setImageResource(
            if (isGirl) R.drawable.card_girl else R.drawable.card_boy
        )

        /* Background tint */
        binding.rootLayout.setBackgroundColor(
            if (isGirl) 0xFF1A0812.toInt() else 0xFF08101A.toInt()
        )

        /* Populate text overlays */
        populateCardText(isGirl)

        /* Show all text overlays immediately */
        setTextOverlaysVisible(true)

        startCountdown()
    }

    override fun onDestroy()
    {
        super.onDestroy()
        countdownTimer?.cancel()
    }


    /***************************************************************************
     * Card text population
     **************************************************************************/

    private fun populateCardText
                (
        isGirl: Boolean
    )
    {
        if (isGirl)
        {
            binding.tvCardName.text    = getString(R.string.card_girl_name)
            binding.tvCardHp.text      = getString(R.string.card_girl_hp)
            binding.tvType1.text       = getString(R.string.card_girl_type1)
            binding.tvType2.text       = getString(R.string.card_girl_type2)
            binding.tvMove1Name.text   = getString(R.string.card_girl_move1_name)
            binding.tvMove1Dmg.text    = getString(R.string.card_girl_move1_dmg)
            binding.tvMove1Desc.text   = getString(R.string.card_girl_move1_desc)
            binding.tvMove2Name.text   = getString(R.string.card_girl_move2_name)
            binding.tvMove2Dmg.text    = getString(R.string.card_girl_move2_dmg)
            binding.tvMove2Desc.text   = getString(R.string.card_girl_move2_desc)
            binding.tvFlavor.text      = getString(R.string.card_girl_flavor)
            binding.tvCardNumber.text  = getString(R.string.card_girl_number)
            binding.tvRevealText.text  = "It's a girl!! \uD83D\uDC67"
        }
        else
        {
            binding.tvCardName.text    = getString(R.string.card_boy_name)
            binding.tvCardHp.text      = getString(R.string.card_boy_hp)
            binding.tvType1.text       = getString(R.string.card_boy_type1)
            binding.tvType2.text       = getString(R.string.card_boy_type2)
            binding.tvMove1Name.text   = getString(R.string.card_boy_move1_name)
            binding.tvMove1Dmg.text    = getString(R.string.card_boy_move1_dmg)
            binding.tvMove1Desc.text   = getString(R.string.card_boy_move1_desc)
            binding.tvMove2Name.text   = getString(R.string.card_boy_move2_name)
            binding.tvMove2Dmg.text    = getString(R.string.card_boy_move2_dmg)
            binding.tvMove2Desc.text   = getString(R.string.card_boy_move2_desc)
            binding.tvFlavor.text      = getString(R.string.card_boy_flavor)
            binding.tvCardNumber.text  = getString(R.string.card_boy_number)
            binding.tvRevealText.text  = "It's a boy!! \uD83D\uDC66"
        }
    }


    /***************************************************************************
     * Countdown then scale-in
     **************************************************************************/

    private fun startCountdown()
    {
        /* Card starts invisible and scaled to zero */
        binding.cardContainer.visibility = View.INVISIBLE
        binding.cardContainer.scaleX     = 0f
        binding.cardContainer.scaleY     = 0f
        binding.tvCountdown.visibility   = View.VISIBLE
        binding.tvCountdown.text         = COUNTDOWN_SECONDS.toString()

        countdownTimer = object : CountDownTimer(
            (COUNTDOWN_SECONDS * 1000).toLong(), 1000
        )
        {
            override fun onTick(millisUntilFinished: Long)
            {
                val secondsLeft = (millisUntilFinished / 1000) + 1
                binding.tvCountdown.text = secondsLeft.toString()

                binding.tvCountdown.animate()
                    .scaleX(1.5f).scaleY(1.5f).setDuration(120)
                    .withEndAction {
                        binding.tvCountdown.animate()
                            .scaleX(1.0f).scaleY(1.0f).setDuration(250).start()
                    }.start()
            }

            override fun onFinish()
            {
                binding.tvCountdown.visibility   = View.INVISIBLE
                binding.cardContainer.visibility = View.VISIBLE

                /* Scale card in with overshoot pop */
                binding.cardContainer.animate()
                    .scaleX(1.0f)
                    .scaleY(1.0f)
                    .setDuration(600)
                    .setInterpolator(OvershootInterpolator(1.2f))
                    .start()
            }
        }.start()
    }


    /***************************************************************************
     * Helpers
     **************************************************************************/

    private fun setTextOverlaysVisible
                (
        visible: Boolean
    )
    {
        val v = if (visible) View.VISIBLE else View.INVISIBLE
        binding.tvCardName.visibility   = v
        binding.tvCardHp.visibility     = v
        binding.layoutTypes.visibility  = v
        binding.tvMove1Name.visibility  = v
        binding.tvMove1Dmg.visibility   = v
        binding.tvMove1Desc.visibility  = v
        binding.tvMove2Name.visibility  = v
        binding.tvMove2Dmg.visibility   = v
        binding.tvMove2Desc.visibility  = v
        binding.tvFlavor.visibility     = v
        binding.tvCardNumber.visibility = v
        binding.tvRevealText.visibility  = v
    }
}