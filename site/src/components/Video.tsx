import React, {useState} from 'react';

const id = 'SWrLO1bKi5s';

/** YouTube is asked for nothing until somebody wants to see the video. */
export default function Video({caption}: {caption?: React.ReactNode}) {
  const [plays, setPlays] = useState(false);
  const style: React.CSSProperties = {display: 'block', width: '100%', height: 'auto', aspectRatio: '16 / 9', border: 0, borderRadius: 12};
  return (
    <figure className="blog-figure">
      {plays ? (
        <iframe
          style={style}
          src={`https://www.youtube-nocookie.com/embed/${id}?autoplay=1&rel=0`}
          title="PocketNT, from the download of Windows to its desktop"
          allow="autoplay; encrypted-media; fullscreen; picture-in-picture"
          referrerPolicy="strict-origin-when-cross-origin"
          allowFullScreen
        />
      ) : (
        <a
          href={`https://youtu.be/${id}`}
          onClick={(e) => {
            if (e.metaKey || e.ctrlKey || e.shiftKey) return;
            e.preventDefault();
            setPlays(true);
          }}>
          <img style={style} src="/images/video.jpg" width={1280} height={720} alt="Play the video: PocketNT on a phone, from the download of Windows to its programs" />
        </a>
      )}
      <figcaption>{caption ?? 'PocketNT 0.1.0 on a Pixel 10 Pro, 1:49. Where it is sped up, it says so. It plays from YouTube.'}</figcaption>
    </figure>
  );
}
